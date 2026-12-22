#include "burndot/pricing.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace burndot {
namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

struct TokenRates {
    double input = kNaN;
    double output = kNaN;
    double cache_read = kNaN;
    double cache_write = kNaN;
    double cache_write_1h = kNaN;
    double input_long = kNaN;
    double output_long = kNaN;
    double cache_read_long = kNaN;
    double cache_write_long = kNaN;
    double cache_write_1h_long = kNaN;
    int long_threshold = 0;
    bool any = false;
};

// One band of a price that grows with the prompt (LiteLLM "tiered_pricing", e.g. Alibaba's Qwen rows): the rates
// apply when a request's prompt is above `above` tokens.
struct PromptTier {
    double above = 0;
    TokenRates rates;
};

struct ModelPrice {
    TokenRates standard;
    std::vector<PromptTier> tiers;  // Ascending; empty for a flat price.
    TokenRates fast;
    TokenRates flex;
    TokenRates ultra;
    bool has_fast = false;
    bool has_flex = false;
    bool has_ultra = false;
    bool estimated = false;
};

std::string lower_ascii(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

double read_num(yyjson_val* object, const std::string& key, bool& any) {
    yyjson_val* value = object ? yyjson_obj_get(object, key.c_str()) : nullptr;
    if (!value || !yyjson_is_num(value)) return kNaN;
    any = true;
    return yyjson_get_num(value);
}

void read_rates(yyjson_val* object, const char* suffix, TokenRates& rates) {
    const std::string tail = suffix ? suffix : "";
    rates.input = read_num(object, "input_cost_per_token" + tail, rates.any);
    rates.output = read_num(object, "output_cost_per_token" + tail, rates.any);
    rates.cache_read = read_num(object, "cache_read_input_token_cost" + tail, rates.any);
    rates.cache_write = read_num(object, "cache_creation_input_token_cost" + tail, rates.any);
    rates.cache_write_1h = read_num(object, "cache_creation_input_token_cost_above_1hr" + tail, rates.any);
    const std::pair<int, const char*> bands[] = {{272000, "_above_272k_tokens"}, {200000, "_above_200k_tokens"}};
    for (const auto& band : bands) {
        const double input = read_num(object, "input_cost_per_token" + std::string(band.second) + tail, rates.any);
        if (std::isnan(input)) continue;
        rates.long_threshold = band.first;
        rates.input_long = input;
        rates.output_long = read_num(object, "output_cost_per_token" + std::string(band.second) + tail, rates.any);
        rates.cache_read_long =
            read_num(object, "cache_read_input_token_cost" + std::string(band.second) + tail, rates.any);
        rates.cache_write_long =
            read_num(object, "cache_creation_input_token_cost" + std::string(band.second) + tail, rates.any);
        rates.cache_write_1h_long =
            read_num(object, "cache_creation_input_token_cost_above_1hr" + std::string(band.second) + tail, rates.any);
        break;
    }
}

// Reads LiteLLM's "tiered_pricing" list, [{"range":[0,32000],"input_cost_per_token":...},...]. A malformed band
// drops the whole list, so a half-read table never prices a long prompt at a short-prompt rate.
std::vector<PromptTier> read_tiers(yyjson_val* object) {
    std::vector<PromptTier> tiers;
    yyjson_val* list = object ? yyjson_obj_get(object, "tiered_pricing") : nullptr;
    if (!list || !yyjson_is_arr(list)) return tiers;
    std::size_t index = 0;
    std::size_t count = 0;
    yyjson_val* band = nullptr;
    yyjson_arr_foreach(list, index, count, band) {
        yyjson_val* range = yyjson_is_obj(band) ? yyjson_obj_get(band, "range") : nullptr;
        yyjson_val* low = range && yyjson_is_arr(range) ? yyjson_arr_get_first(range) : nullptr;
        if (!low || !yyjson_is_num(low)) return {};
        PromptTier tier;
        tier.above = yyjson_get_num(low);
        read_rates(band, "", tier.rates);
        if (std::isnan(tier.rates.input) || std::isnan(tier.rates.output)) return {};
        if (!tiers.empty() && !(tier.above > tiers.back().above)) return {};
        tiers.push_back(tier);
    }
    if (!tiers.empty() && tiers.front().above != 0) return {};
    return tiers;
}

std::string price_identity(const UsageRecord& record) {
    if (record.model == "gpt-reserve") return "gpt-5.6-luna";
    // Mistral Vibe 2 logs its own aliases, not the API model: "devstral-2" ran Devstral 2 (then served as
    // mistral-vibe-cli-latest, now Mistral Medium) and "devstral-small" Devstral Small.
    if (record.source == Source::MistralVibe) {
        if (record.model == "devstral-2") return "devstral-medium-latest";
        if (record.model == "devstral-small") return "devstral-small-latest";
    }
    if (record.model == "codex-auto-review") {
        std::int64_t cutoff = 0;
        parse_timestamp_ms("2026-07-30T00:00:00Z", cutoff);
        // The published auto-review window uses gpt-5.4 from 2026-03-05 through 2026-07-29,
        // and gpt-5.6-luna from 2026-07-30. Earlier rows use the March rate as well.
        if (record.timestamp_ms >= cutoff) return "gpt-5.6-luna";
        return "gpt-5.4";
    }
    return record.model;
}

// strip_levels: the name may end in a thinking level, as Antigravity and Devin write it ("gemini-3.8-flash-high",
// "claude-opus-5-5-medium"). The level does not change the per-token price, so the name without it is
// tried too, and so is the name without Antigravity's subagent "-tiered" mark. Gemini names are always tried that way.
std::vector<std::string> candidates_for(const std::string& model, bool strip_levels) {
    std::vector<std::string> names;
    auto add = [&](std::string value) {
        if (value.empty()) return;
        for (const auto& existing : names) {
            if (existing == value) return;
        }
        names.push_back(std::move(value));
    };
    add(model);
    const auto slash = model.rfind('/');
    if (slash != std::string::npos) add(model.substr(slash + 1));
    // Grows while it runs, so "-thinking-high" loses both parts.
    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::string base = names[i];
        if (base.size() > 6 && base.compare(base.size() - 6, 6, "-build") == 0) add(base.substr(0, base.size() - 6));
        if (!strip_levels && base.rfind("gemini-", 0) != 0) continue;
        // Antigravity runs its subagents on "tiered" aliases ("gemini-4-hydrogen-tiered-high" is shown as
        // "Gemini 4 Hydrogen (High)"); the tier is not part of the priced model name.
        if (base.size() > 7 && base.compare(base.size() - 7, 7, "-tiered") == 0) add(base.substr(0, base.size() - 7));
        for (const char* level :
             {"-extra-low", "-minimal", "-medium", "-xhigh", "-high", "-low", "-max", "-thinking"}) {
            const std::size_t n = std::char_traits<char>::length(level);
            if (base.size() > n && base.compare(base.size() - n, n, level) == 0) {
                add(base.substr(0, base.size() - n));
                break;
            }
        }
    }
    const std::size_t grown = names.size();
    for (std::size_t i = 0; i < grown; ++i) {
        const std::string base = names[i];
        add("xai/" + base);
        add("x-ai/" + base);
        add("openai/" + base);
        add("anthropic/" + base);
        add("anthropic." + base + "-v1:0");
        if (base.rfind("gemini-", 0) == 0) add("gemini/" + base);
        // First-party rows of vendors whose agents log the bare model id. Tried by the model's own family only, so
        // a model served by several platforms (DeepSeek on Alibaba, GLM on Mistral) is never priced at a reseller.
        const std::string lower = lower_ascii(base);
        if (lower.rfind("glm-", 0) == 0) add("zai/" + base);
        if (lower.rfind("kimi-", 0) == 0 || lower.rfind("moonshot-", 0) == 0) add("moonshot/" + base);
        if (lower.rfind("qwen", 0) == 0 || lower.rfind("qwq-", 0) == 0) add("dashscope/" + base);
        if (lower.rfind("minimax-m", 0) == 0) add("minimax/" + base);
        for (const char* family : {"mistral-", "devstral-", "codestral-", "magistral-", "ministral-", "pixtral-",
                                   "open-mistral-", "open-mixtral-"}) {
            if (lower.rfind(family, 0) == 0) {
                add("mistral/" + base);
                break;
            }
        }
    }
    return names;
}

double pick(const TokenRates* tier, double tier_value, double base_value) {
    if (tier && !std::isnan(tier_value)) return tier_value;
    return base_value;
}

}  // namespace

struct PriceTable::Impl {
    std::unordered_map<std::string, ModelPrice> models;
    std::unordered_map<std::string, std::string> by_lower;
};

PriceTable::PriceTable() : impl_(std::make_unique<Impl>()) {}
PriceTable::~PriceTable() = default;
PriceTable::PriceTable(PriceTable&&) noexcept = default;
PriceTable& PriceTable::operator=(PriceTable&&) noexcept = default;

bool PriceTable::load_json(std::string_view json, std::string& error) {
    YyDoc doc = parse_json(json);
    yyjson_val* root = doc.root();
    if (!root || !yyjson_is_obj(root)) {
        error = "Price snapshot is not a JSON object";
        return false;
    }
    impl_->models.clear();
    impl_->by_lower.clear();
    yyjson_obj_iter iter;
    yyjson_obj_iter_init(root, &iter);
    yyjson_val* key = nullptr;
    while ((key = yyjson_obj_iter_next(&iter))) {
        if (!yyjson_is_str(key)) continue;
        const char* name = yyjson_get_str(key);
        if (!name || name[0] == '_') continue;
        yyjson_val* value = yyjson_obj_iter_get_val(key);
        if (!yyjson_is_obj(value)) continue;
        ModelPrice price;
        read_rates(value, "", price.standard);
        price.tiers = read_tiers(value);
        // A tiered row may have no flat rate; its first band stands in wherever one is needed.
        if (!price.tiers.empty() && (std::isnan(price.standard.input) || std::isnan(price.standard.output)))
            price.standard = price.tiers.front().rates;
        if (std::isnan(price.standard.input) || std::isnan(price.standard.output)) continue;
        read_rates(value, "_priority", price.fast);
        read_rates(value, "_flex", price.flex);
        read_rates(value, "_ultrafast", price.ultra);
        price.has_fast = !std::isnan(price.fast.input) || !std::isnan(price.fast.output);
        price.has_flex = !std::isnan(price.flex.input) || !std::isnan(price.flex.output);
        price.has_ultra = !std::isnan(price.ultra.input) || !std::isnan(price.ultra.output);
        price.estimated = jbool(value, "burndot_estimated") || jbool(value, "estimated");
        const std::string id = name;
        impl_->models.emplace(id, std::move(price));
        impl_->by_lower.emplace(lower_ascii(id), id);
    }
    if (impl_->models.empty()) {
        error = "Price snapshot has no usable model rates";
        return false;
    }
    return true;
}

bool PriceTable::load_file(const std::filesystem::path& path, std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "Could not open price snapshot";
        return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return load_json(buffer.str(), error);
}

#include "embedded_prices.inc"

std::string embedded_prices_text() {
    return std::string(reinterpret_cast<const char*>(kEmbeddedPrices), kEmbeddedPricesSize);
}

std::string builtin_price_date() {
    const std::string text = embedded_prices_text();
    const auto key = text.find("\"retrieved\"");
    if (key == std::string::npos || key > 4096) return {};
    const auto open = text.find('"', text.find(':', key) + 1);
    if (open == std::string::npos) return {};
    const std::string date = text.substr(open + 1, 10);
    const bool shaped = date.size() == 10 && date[4] == '-' && date[7] == '-';
    return shaped ? date : std::string();
}

std::string_view model_vendor(std::string_view model) {
    std::string name;
    for (char c : model) name.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
    // A provider prefix ("anthropic.", "openrouter/", "bedrock/") comes before the model's own name.
    const auto has = [&](std::string_view part) { return name.find(part) != std::string::npos; };
    if (has("deepseek")) return "DeepSeek";
    if (has("claude") || has("anthropic")) return "Anthropic";
    if (has("gemini") || has("gemma") || has("google")) return "Google";
    if (has("grok") || has("xai")) return "xAI";
    const std::size_t slash = name.find_last_of("/.:");
    const std::string_view own = std::string_view(name).substr(slash == std::string::npos ? 0 : slash + 1);
    if (has("gpt") || has("openai") || has("codex") || (own.size() >= 2 && own[0] == 'o' && own[1] >= '0' && own[1] <= '9'))
        return "OpenAI";
    return {};
}

bool PriceTable::load_embedded() {
    std::string error;
    return load_json(embedded_prices_text(), error);
}

std::size_t PriceTable::size() const { return impl_->models.size(); }

namespace {

#include "cn_holidays.inc"

bool beijing_holiday(int ymd) { return std::binary_search(std::begin(kCnOffDays), std::end(kCnOffDays), ymd); }

bool beijing_makeup(int ymd) { return std::binary_search(std::begin(kCnWorkDays), std::end(kCnWorkDays), ymd); }

CivilDate utc_date(std::int64_t epoch_ms) {
    TimeZone utc;
    std::string error;
    TimeZone::parse("UTC", utc, error);
    return utc.to_local_date(epoch_ms);
}

}  // namespace

int cn_holiday_last_year() { return kCnHolidayLastYear; }
int cn_holiday_first_year() { return kCnHolidayFirstYear; }

bool deepseek_is_peak(std::int64_t epoch_ms, bool exclude_cn_holidays) {
    if (epoch_ms < 0) epoch_ms = 0;
    const std::int64_t sec = epoch_ms / 1000;
    const int hour = static_cast<int>((sec % 86400) / 3600);
    const bool peak_hour = (hour >= 1 && hour < 4) || (hour >= 6 && hour < 10);
    const CivilDate utc = utc_date(epoch_ms);
    const bool weekday = weekday_monday0(utc) <= 4;
    if (!exclude_cn_holidays) return weekday && peak_hour;
    const CivilDate china = utc_date(epoch_ms + 8LL * 3600 * 1000);
    const int china_ymd = china.year * 10000 + china.month * 100 + china.day;
    if (beijing_holiday(china_ymd)) return false;
    if (beijing_makeup(china_ymd)) return peak_hour;
    return weekday && peak_hour;
}

namespace {

bool deepseek_provider(std::string_view provider) {
    if (provider.empty()) return true;
    std::string lower(provider);
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return lower == "deepseek" || lower.rfind("deepseek-", 0) == 0;
}

struct DsRate {
    const char* id;
    double hit_peak;
    double miss_peak;
    double out_peak;
};

// USD per token at the peak rate. Off-peak is half. Retrieved 2026-12-01 from
// https://api-docs.deepseek.com/quick_start/pricing/ (page dated through the 2026-09-10 flash prices).
const DsRate kDeepSeek[] = {
    {"deepseek-flash", 0.006 / 1000000.0, 0.30 / 1000000.0, 1.2 / 1000000.0},
    {"deepseek-v4-flash", 0.006 / 1000000.0, 0.30 / 1000000.0, 1.2 / 1000000.0},
    {"deepseek-v4-flash-vision-exp", 0.006 / 1000000.0, 0.30 / 1000000.0, 1.2 / 1000000.0},
    {"deepseek-v4-pro", 0.044 / 1000000.0, 1.32 / 1000000.0, 3.96 / 1000000.0},
};

const DsRate* deepseek_lookup(const std::string& lower) {
    for (const auto& rate : kDeepSeek) {
        if (lower == rate.id) return &rate;
    }
    return nullptr;
}

const DsRate* deepseek_rate(std::string_view model) {
    std::string lower(model);
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (const DsRate* rate = deepseek_lookup(lower)) return rate;
    // Pi logs a route id such as deepseek/deepseek-flash. The official row is the part after the slash.
    const auto slash = lower.rfind('/');
    if (slash == std::string::npos || slash + 1 >= lower.size()) return nullptr;
    return deepseek_lookup(lower.substr(slash + 1));
}

}  // namespace

PriceTable::Quote PriceTable::cost_for(const UsageRecord& record, std::string_view tier, bool exclude_cn_holidays,
                                       QuoteParts* parts) const {
    if (const DsRate* rate = deepseek_provider(record.route_provider) ? deepseek_rate(record.model) : nullptr) {
        Quote quote;
        const double scale = deepseek_is_peak(record.timestamp_ms, exclude_cn_holidays) ? 1.0 : 0.5;
        quote.found = true;
        quote.estimated = true;
        quote.usd = static_cast<double>(record.cache_read_tokens) * rate->hit_peak * scale +
                    (static_cast<double>(record.input_tokens) + static_cast<double>(record.cache_creation_tokens)) *
                        rate->miss_peak * scale +
                    static_cast<double>(record.output_tokens) * rate->out_peak * scale;
        if (parts) {
            parts->cache_read = static_cast<double>(record.cache_read_tokens) * rate->hit_peak * scale;
            parts->input = static_cast<double>(record.input_tokens) * rate->miss_peak * scale;
            parts->cache_write = static_cast<double>(record.cache_creation_tokens) * rate->miss_peak * scale;
            parts->output = static_cast<double>(record.output_tokens) * rate->out_peak * scale;
            parts->cache_read_as_input = static_cast<double>(record.cache_read_tokens) * rate->miss_peak * scale;
        }
        return quote;
    }
    Quote quote;
    const ModelPrice* price = nullptr;
    for (const auto& name : candidates_for(price_identity(record),
                                           record.source == Source::Antigravity || record.source == Source::Devin)) {
        if (auto it = impl_->models.find(name); it != impl_->models.end()) {
            price = &it->second;
            break;
        }
        if (auto it = impl_->by_lower.find(lower_ascii(name)); it != impl_->by_lower.end()) {
            price = &impl_->models.find(it->second)->second;
            break;
        }
    }
    if (!price) return quote;

    // A tiered price is chosen by the size of this request's prompt; the whole request is billed at that band.
    const TokenRates* standard = price->tiers.empty() ? &price->standard : &price->tiers.front().rates;
    const auto prompt = static_cast<double>(prompt_tokens(record));
    for (const auto& band : price->tiers) {
        if (prompt > band.above) standard = &band.rates;
    }

    const TokenRates* overlay = nullptr;
    if (tier == "fast" && price->has_fast)
        overlay = &price->fast;
    else if (tier == "flex" && price->has_flex)
        overlay = &price->flex;
    else if (tier == "ultrafast" && price->has_ultra)
        overlay = &price->ultra;

    const int threshold = overlay && overlay->long_threshold ? overlay->long_threshold : standard->long_threshold;
    const bool long_context = record.source != Source::Grok && threshold > 0 && prompt > threshold;

    double input = pick(overlay, overlay ? overlay->input : kNaN, standard->input);
    double output = pick(overlay, overlay ? overlay->output : kNaN, standard->output);
    double cache_read = pick(overlay, overlay ? overlay->cache_read : kNaN, standard->cache_read);
    double cache_write = pick(overlay, overlay ? overlay->cache_write : kNaN, standard->cache_write);
    double cache_1h = pick(overlay, overlay ? overlay->cache_write_1h : kNaN, standard->cache_write_1h);
    if (long_context) {
        const double input_long = pick(overlay, overlay ? overlay->input_long : kNaN, standard->input_long);
        const double output_long = pick(overlay, overlay ? overlay->output_long : kNaN, standard->output_long);
        const double read_long =
            pick(overlay, overlay ? overlay->cache_read_long : kNaN, standard->cache_read_long);
        const double write_long =
            pick(overlay, overlay ? overlay->cache_write_long : kNaN, standard->cache_write_long);
        const double hour_long =
            pick(overlay, overlay ? overlay->cache_write_1h_long : kNaN, standard->cache_write_1h_long);
        if (!std::isnan(input_long)) input = input_long;
        if (!std::isnan(output_long)) output = output_long;
        if (!std::isnan(read_long)) cache_read = read_long;
        if (!std::isnan(write_long)) cache_write = write_long;
        if (!std::isnan(hour_long)) cache_1h = hour_long;
    }
    if (std::isnan(input) || std::isnan(output)) return quote;
    if (std::isnan(cache_read)) cache_read = record.source == Source::Claude ? input * 0.1 : input;
    // A free cache write on a paid model is a vendor's free cache storage (Z.ai), not free tokens: the written
    // tokens are still billed as input.
    if (cache_write == 0 && input > 0) cache_write = input;
    if (std::isnan(cache_write)) cache_write = record.source == Source::Claude ? input * 1.25 : input;
    if (std::isnan(cache_1h)) cache_1h = record.source == Source::Claude ? input * 2.0 : cache_write;
    // Pi keeps the one-hour write count but prices every write at the ordinary write rate.
    if (record.source == Source::Pi) cache_1h = cache_write;

    const std::int64_t one_hour = std::min(record.cache_creation_1h_tokens, record.cache_creation_tokens);
    const std::int64_t five_minute = record.cache_creation_tokens - one_hour;
    quote.found = true;
    quote.estimated = price->estimated;
    quote.usd = static_cast<double>(record.input_tokens) * input + static_cast<double>(record.output_tokens) * output +
                static_cast<double>(record.cache_read_tokens) * cache_read +
                static_cast<double>(five_minute) * cache_write + static_cast<double>(one_hour) * cache_1h;
    if (parts) {
        parts->input = static_cast<double>(record.input_tokens) * input;
        parts->output = static_cast<double>(record.output_tokens) * output;
        parts->cache_read = static_cast<double>(record.cache_read_tokens) * cache_read;
        parts->cache_write = static_cast<double>(five_minute) * cache_write + static_cast<double>(one_hour) * cache_1h;
        parts->cache_read_as_input = static_cast<double>(record.cache_read_tokens) * input;
    }
    return quote;
}

}  // namespace burndot
