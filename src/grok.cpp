#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace burndot {
namespace {

struct Part {
    std::string model;
    std::int64_t input = 0;
    std::int64_t cached = 0;
    std::int64_t created = 0;
    std::int64_t output = 0;
    std::int64_t reasoning = 0;
    std::optional<double> ticks;
};

std::int64_t field_i64(yyjson_val* object, const char* camel, const char* snake) {
    if (auto value = jint_key(object, camel)) return nonneg(value);
    if (snake) {
        if (auto value = jint_key(object, snake)) return nonneg(value);
    }
    return 0;
}

Part read_part(const std::string& model, yyjson_val* usage) {
    Part part;
    part.model = model.empty() ? "unknown" : model;
    part.input = field_i64(usage, "inputTokens", "input_tokens");
    part.cached = field_i64(usage, "cachedReadTokens", "cached_read_tokens");
    part.created = field_i64(usage, "cacheCreationTokens", "cache_creation_tokens");
    part.output = field_i64(usage, "outputTokens", "output_tokens");
    part.reasoning = field_i64(usage, "reasoningTokens", "reasoning_tokens");
    if (auto ticks = jreal_key(usage, "costUsdTicks"))
        part.ticks = *ticks;
    else if (auto snake_ticks = jreal_key(usage, "cost_usd_ticks"))
        part.ticks = *snake_ticks;
    return part;
}

UsageRecord split_part(const Part& part, std::optional<double> cost) {
    UsageRecord record;
    record.source = Source::Grok;
    record.model = part.model;
    std::int64_t cached = part.cached;
    std::int64_t created = part.created;
    if (cached > part.input) cached = part.input;
    if (created > part.input - cached) created = part.input - cached;
    record.input_tokens = part.input - cached - created;
    record.cache_read_tokens = cached;
    record.cache_creation_tokens = created;
    record.output_tokens = part.output;
    record.reasoning_tokens = part.reasoning > part.output ? part.output : part.reasoning;
    record.stored_cost_usd = cost;
    return record;
}

}  // namespace

std::vector<UsageRecord> dedup_grok(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> by_turn;
    std::vector<UsageRecord> stage;
    for (auto& record : records) {
        if (record.source != Source::Grok) {
            stage.push_back(std::move(record));
            continue;
        }
        if (record.turn_id.empty()) {
            stage.push_back(std::move(record));
            continue;
        }
        const std::string key = record.session_id + "\n" + record.turn_id + "\n" + record.model;
        if (auto it = by_turn.find(key); it != by_turn.end()) {
            stage[it->second] = std::move(record);
        } else {
            by_turn.emplace(key, stage.size());
            stage.push_back(std::move(record));
        }
    }
    std::unordered_map<std::string, std::size_t> by_fingerprint;
    std::vector<UsageRecord> kept;
    for (auto& record : stage) {
        if (record.source != Source::Grok || record.verbatim_key.empty()) {
            kept.push_back(std::move(record));
            continue;
        }
        if (!by_fingerprint.emplace(record.verbatim_key, kept.size()).second) continue;
        kept.push_back(std::move(record));
    }
    return kept;
}

ParseResult parse_grok_jsonl(std::string_view text, std::string session_id, std::string path,
                             std::int64_t fallback_ms) {
    ParseResult result;
    int bad_lines = 0;
    int sequence = 0;
    for_each_line(text, [&](int line_no, std::string_view line) {
        if (line.size() >= 256 && line.find("turn_completed") == std::string_view::npos &&
            line.find("turn.completed") == std::string_view::npos) {
            return;
        }
        YyDoc doc = parse_json(line);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) {
            ++bad_lines;
            return;
        }
        yyjson_val* update = root;
        if (yyjson_val* params = jobj(root, "params")) {
            if (yyjson_val* inner = jobj(params, "update")) update = inner;
        }
        const char* kind = jstr(update, "sessionUpdate");
        if (!kind) return;
        const std::string_view kind_text(kind);
        if (kind_text != "turn_completed" && kind_text != "turn.completed") return;
        yyjson_val* usage = jobj(update, "usage");
        if (usage && !yyjson_is_obj(usage)) usage = nullptr;
        yyjson_val* models = usage ? jobj(usage, "modelUsage") : nullptr;
        if (!models) models = jobj(update, "modelUsage");
        if (models && !yyjson_is_obj(models)) models = nullptr;
        if (!usage && !models) return;

        std::int64_t timestamp_ms = 0;
        bool have_time = false;
        const char* timestamp = jstr(update, "timestamp");
        if (!timestamp) timestamp = jstr(root, "timestamp");
        if (!timestamp) timestamp = jstr(update, "completedAt");
        if (timestamp) have_time = parse_timestamp_ms(timestamp, timestamp_ms);
        if (!have_time) {
            auto epoch = jint_key(update, "timestamp");
            if (!epoch) epoch = jint_key(root, "timestamp");
            if (!epoch) epoch = jint_key(update, "completedAt");
            if (epoch && *epoch > 0) {
                timestamp_ms = *epoch >= 100000000000LL ? *epoch : *epoch * 1000LL;
                have_time = true;
            }
        }
        if (!have_time) timestamp_ms = fallback_ms;

        std::string turn_id;
        if (const char* turn = jstr(update, "turnId"))
            turn_id = turn;
        else if (const char* turn_snake = jstr(update, "turn_id"))
            turn_id = turn_snake;
        else if (const char* turn_plain = jstr(update, "id"))
            turn_id = turn_plain;

        std::vector<Part> parts;
        if (models) {
            yyjson_obj_iter iter;
            yyjson_obj_iter_init(models, &iter);
            yyjson_val* key = nullptr;
            while ((key = yyjson_obj_iter_next(&iter))) {
                yyjson_val* value = yyjson_obj_iter_get_val(key);
                if (!yyjson_is_str(key) || !yyjson_is_obj(value)) continue;
                if (!object_counts_ok(value)) {
                    result.warnings.push_back(
                        {path, "Line " + std::to_string(line_no) + ": unsupported token count", WarningKind::Skipped});
                    return;
                }
                parts.push_back(read_part(yyjson_get_str(key), value));
            }
        }
        if (parts.empty() && usage) {
            if (!object_counts_ok(usage)) {
                result.warnings.push_back(
                    {path, "Line " + std::to_string(line_no) + ": unsupported token count", WarningKind::Skipped});
                return;
            }
            const char* model_name = jstr(usage, "model");
            if (!model_name) model_name = jstr(update, "model");
            parts.push_back(read_part(model_name ? model_name : "unknown", usage));
        }

        std::optional<double> turn_cost;
        auto read_ticks = [](yyjson_val* object) -> std::optional<double> {
            if (!object) return std::nullopt;
            if (auto ticks = jreal_key(object, "costUsdTicks")) return ticks;
            if (auto ticks = jreal_key(object, "cost_usd_ticks")) return ticks;
            return std::nullopt;
        };
        if (auto ticks = read_ticks(usage)) {
            if (*ticks >= 0) turn_cost = *ticks / 10000000000.0;
        } else if (auto update_ticks = read_ticks(update)) {
            if (*update_ticks >= 0) turn_cost = *update_ticks / 10000000000.0;
        }
        const bool any_part_ticks =
            std::any_of(parts.begin(), parts.end(), [](const Part& part) { return part.ticks.has_value(); });
        double weight_sum = 0;
        if (!any_part_ticks && turn_cost && parts.size() > 1) {
            for (const auto& part : parts) weight_sum += static_cast<double>(part.input + part.output);
        }

        // No token weight means the turn cost cannot be split. Keep it once, on an unattributed row.
        const bool unsplit = !any_part_ticks && turn_cost.has_value() && parts.size() > 1 && weight_sum <= 0;
        int part_index = 0;
        for (const auto& part : parts) {
            std::optional<double> cost;
            if (part.ticks && *part.ticks >= 0)
                cost = *part.ticks / 10000000000.0;
            else if (!any_part_ticks && turn_cost && !unsplit) {
                if (parts.size() == 1)
                    cost = turn_cost;
                else
                    cost = *turn_cost * (static_cast<double>(part.input + part.output) / weight_sum);
            }
            UsageRecord record = split_part(part, cost);
            if (classified_tokens(record) == 0 && !record.stored_cost_usd) continue;
            record.session_id = session_id;
            record.source_path = path;
            record.timestamp_ms = timestamp_ms;
            record.turn_id = turn_id;
            record.sequence = sequence++;
            std::string fingerprint =
                std::to_string(timestamp_ms) + "\n" + record.model + "\n" + std::to_string(record.input_tokens) + "\n" +
                std::to_string(record.output_tokens) + "\n" + std::to_string(record.cache_read_tokens) + "\n" +
                std::to_string(record.cache_creation_tokens) + "\n" +
                (record.stored_cost_usd ? std::to_string(*record.stored_cost_usd) : "-");
            if (timestamp_ms <= 0)
                fingerprint += "\n" + path + "\n" + std::to_string(line_no) + "\n" + std::to_string(part_index);
            record.verbatim_key = std::move(fingerprint);
            result.records.push_back(std::move(record));
            ++part_index;
        }
        if (unsplit) {
            UsageRecord record;
            record.source = Source::Grok;
            record.model = "unattributed";
            record.stored_cost_usd = turn_cost;
            record.session_id = session_id;
            record.source_path = path;
            record.timestamp_ms = timestamp_ms;
            record.turn_id = turn_id;
            record.sequence = sequence++;
            record.verbatim_key =
                std::to_string(timestamp_ms) + "\nunattributed\n" + path + "\n" + std::to_string(line_no);
            result.records.push_back(std::move(record));
        }
    });
    if (bad_lines > 0) {
        result.warnings.push_back(
            {path, "Skipped " + std::to_string(bad_lines) + " unreadable JSON lines", WarningKind::Skipped});
    }
    return result;
}

}  // namespace burndot
