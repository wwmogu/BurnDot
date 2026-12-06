#include "burndot/analysis.hpp"

#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace burndot {
namespace {

// Days since 1970-01-01 for a proleptic Gregorian date (H. Hinnant's days_from_civil).
std::int64_t day_number(CivilDate date) {
    const int y = date.year - (date.month <= 2 ? 1 : 0);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int mp = (date.month + 9) % 12;
    const int doy = (153 * mp + 2) / 5 + date.day - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return static_cast<std::int64_t>(era) * 146097 + doe - 719468;
}

int ymd_of(CivilDate date) { return date.year * 10000 + date.month * 100 + date.day; }

struct Acc {
    bool overflow = false;
    void tokens(std::int64_t& slot, std::int64_t amount) {
        if (!checked_add(slot, amount)) overflow = true;
    }
    void usage(UsageTotal& slot, std::int64_t amount, const RecordCost& cost) {
        tokens(slot.tokens, amount);
        slot.cost += cost.usd;
        if (cost.unpriced) slot.unpriced = true;
    }
};

struct WindowAcc {
    std::unordered_map<std::string, ModelUsage> models;
    struct Project {
        ProjectUsage row;
        std::unordered_set<std::string> sessions;
    };
    std::unordered_map<std::string, Project> projects;
};

std::int64_t record_tokens(const UsageRecord& record, Acc& acc) {
    std::int64_t sum = 0;
    for (const std::int64_t part : {record.input_tokens, record.output_tokens, record.cache_creation_tokens,
                                    record.cache_read_tokens, record.unexplained_tokens}) {
        if (!checked_add(sum, part)) {
            acc.overflow = true;
            return sum;
        }
    }
    return sum;
}

void add_split(CostSplit& split, const UsageRecord& record, const RecordCost& cost, Acc& acc) {
    acc.tokens(split.input_tokens, record.input_tokens);
    acc.tokens(split.output_tokens, record.output_tokens);
    acc.tokens(split.cache_write_tokens, record.cache_creation_tokens);
    acc.tokens(split.cache_read_tokens, record.cache_read_tokens);
    acc.tokens(split.other_tokens, record.unexplained_tokens);
    if (cost.split) {
        split.input_cost += cost.parts.input;
        split.output_cost += cost.parts.output;
        split.cache_write_cost += cost.parts.cache_write;
        split.cache_read_cost += cost.parts.cache_read;
        split.cache_read_as_input += cost.parts.cache_read_as_input;
    } else {
        split.logged_cost += cost.usd;
    }
}

// Higher cost first, then more tokens; `name` breaks ties.
template <typename Row, typename Name>
void rank(std::vector<Row>& rows, Name name) {
    std::sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
        if (a.usage.cost != b.usage.cost) return a.usage.cost > b.usage.cost;
        if (a.usage.tokens != b.usage.tokens) return a.usage.tokens > b.usage.tokens;
        return name(a) < name(b);
    });
}

char fold(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }

}  // namespace

std::optional<double> CostSplit::cache_hit_rate() const {
    const double prompt = static_cast<double>(input_tokens) + static_cast<double>(cache_write_tokens) +
                          static_cast<double>(cache_read_tokens);
    if (prompt <= 0) return std::nullopt;
    return static_cast<double>(cache_read_tokens) / prompt;
}

double CostSplit::cache_saving() const { return std::max(0.0, cache_read_as_input - cache_read_cost); }

std::optional<double> change_ratio(double now, double before) {
    if (before <= 0) return std::nullopt;
    return (now - before) / before;
}

LimitForecast forecast_limit(const LimitSnapshot& limit, std::int64_t now_ms) {
    LimitForecast out;
    if (limit.resets_at_ms <= 0 || limit.window_minutes <= 0 || now_ms >= limit.resets_at_ms) return out;
    const double window = static_cast<double>(limit.window_minutes) * 60'000.0;
    const double start = static_cast<double>(limit.resets_at_ms) - window;
    const double elapsed = static_cast<double>(limit.observed_ms) - start;
    if (elapsed < window * kLimitForecastMinShare || elapsed > window) return out;
    const double used = std::max(0.0, limit.used_percent);
    out.known = true;
    out.used_percent = used;
    out.resets_at_ms = limit.resets_at_ms;
    if (used >= 100.0) {
        out.projected_percent = used;
        out.runs_out_ms = limit.observed_ms;
        return out;
    }
    out.projected_percent = used * window / elapsed;
    if (out.projected_percent > 100.0) out.runs_out_ms = static_cast<std::int64_t>(start + elapsed * 100.0 / used);
    return out;
}

std::string project_label(std::string_view project, std::string_view home) {
    if (project.empty()) return {};
    if (project.find('/') != std::string_view::npos || project.find('\\') != std::string_view::npos) {
        std::size_t end = project.size();
        while (end > 0 && (project[end - 1] == '/' || project[end - 1] == '\\')) --end;
        // Home itself: its last folder is the account name.
        std::size_t home_end = home.size();
        while (home_end > 0 && (home[home_end - 1] == '/' || home[home_end - 1] == '\\')) --home_end;
        if (home_end > 0 && home_end == end) {
            bool same = true;
            for (std::size_t i = 0; i < end && same; ++i) {
                const char a = project[i], b = home[i];
                same = ((a == '/' || a == '\\') && (b == '/' || b == '\\')) || fold(a) == fold(b);
            }
            if (same) return "~";
        }
        const std::size_t cut = project.find_last_of("/\\", end == 0 ? 0 : end - 1);
        const std::string_view last =
            cut == std::string_view::npos ? project.substr(0, end) : project.substr(cut + 1, end - cut - 1);
        return last.empty() ? std::string(project) : std::string(last);
    }
    // Encoded names turn every character that is not a letter or digit into '-'; compare in that form.
    std::size_t begin = 0;
    std::size_t end = project.size();
    while (begin < end && !word_char(project[begin])) ++begin;
    while (end > begin && !word_char(project[end - 1])) --end;
    if (begin == end) return std::string(project);
    std::string encoded_home;
    for (const char c : home) encoded_home.push_back(word_char(c) ? fold(c) : '-');
    std::size_t h0 = 0;
    std::size_t h1 = encoded_home.size();
    while (h0 < h1 && encoded_home[h0] == '-') ++h0;
    while (h1 > h0 && encoded_home[h1 - 1] == '-') --h1;
    const std::string_view key = std::string_view(encoded_home).substr(h0, h1 - h0);
    auto matches_at = [&](std::size_t at, std::string_view what) {
        if (end - at < what.size()) return false;
        for (std::size_t i = 0; i < what.size(); ++i) {
            const char c = project[at + i];
            if ((word_char(c) ? fold(c) : '-') != what[i]) return false;
        }
        return true;
    };
    std::size_t start = begin;
    if (!key.empty() && matches_at(begin, key) &&
        (begin + key.size() == end || !word_char(project[begin + key.size()]))) {
        start = begin + key.size();
        if (start == end) return "~";
    } else if (end - begin > 3 && std::isalpha(static_cast<unsigned char>(project[begin])) &&
               !word_char(project[begin + 1]) && !word_char(project[begin + 2])) {
        start = begin + 3;  // a drive, "C--"
    }
    while (start < end && !word_char(project[start])) ++start;
    if (start == end) return std::string(project.substr(begin, end - begin));
    return std::string(project.substr(start, end - start));
}

Analysis build_analysis(const std::vector<UsageRecord>& records, const PriceTable& prices, const ReportOptions& options,
                        std::int64_t now_ms, std::string_view home) {
    Analysis out;
    TimeZone zone;
    if (!TimeZone::parse(options.timezone, zone, out.error)) return out;
    const CivilDate today = zone.to_local_date(now_ms);
    const std::int64_t today_number = day_number(today);
    out.today_ymd = ymd_of(today);
    out.days.resize(kAnalysisDays);
    for (int i = 0; i < kAnalysisDays; ++i)
        out.days[static_cast<std::size_t>(i)].ymd = ymd_of(add_days(today, i - kAnalysisDays + 1));
    for (int w = 0; w < kAnalysisWindowCount; ++w) {
        auto& window = out.windows[static_cast<std::size_t>(w)];
        window.days = kAnalysisWindowDays[static_cast<std::size_t>(w)];
        window.from_ymd = ymd_of(add_days(today, 1 - window.days));
        window.until_ymd = out.today_ymd;
    }
    const int longest = *std::max_element(kAnalysisWindowDays.begin(), kAnalysisWindowDays.end());

    Acc acc;
    std::array<WindowAcc, kAnalysisWindowCount> windows;
    std::unordered_map<std::string, std::string> labels;  // project -> project_label
    for (const auto& record : records) {
        if (record.timestamp_ms <= 0) continue;
        const std::int64_t ago = today_number - day_number(zone.to_local_date(record.timestamp_ms));
        if (ago < 0 || ago >= 2LL * longest) continue;
        const RecordCost cost = cost_of_record(record, prices, options);
        const std::int64_t tokens = record_tokens(record, acc);
        const auto source = static_cast<std::size_t>(source_index(record.source));
        const int bit = 1 << static_cast<int>(source);
        if (ago < kAnalysisDays && source < static_cast<std::size_t>(kSourceCount))
            acc.usage(out.days[static_cast<std::size_t>(kAnalysisDays - 1 - ago)].sources[source], tokens, cost);
        for (int w = 0; w < kAnalysisWindowCount; ++w) {
            auto& window = out.windows[static_cast<std::size_t>(w)];
            if (ago >= window.days) {
                if (ago < 2LL * window.days) acc.usage(window.previous, tokens, cost);
                continue;
            }
            acc.usage(window.total, tokens, cost);
            if (source < static_cast<std::size_t>(kSourceCount)) acc.usage(window.sources[source], tokens, cost);
            add_split(window.split, record, cost, acc);
            auto& here = windows[static_cast<std::size_t>(w)];
            auto& model = here.models[record.model];
            model.model = record.model;
            model.source_mask |= bit;
            acc.usage(model.usage, tokens, cost);
            auto label = labels.find(record.project);
            if (label == labels.end())
                label = labels.emplace(record.project, project_label(record.project, home)).first;
            auto& project = here.projects[label->second];
            project.row.label = label->second;
            project.row.source_mask |= bit;
            acc.usage(project.row.usage, tokens, cost);
            if (!record.session_id.empty())
                project.sessions.insert(std::string(source_name(record.source)) + '\t' + record.session_id);
        }
    }
    for (int w = 0; w < kAnalysisWindowCount; ++w) {
        auto& window = out.windows[static_cast<std::size_t>(w)];
        auto& here = windows[static_cast<std::size_t>(w)];
        window.models.reserve(here.models.size());
        for (auto& [name, row] : here.models) window.models.push_back(std::move(row));
        rank(window.models, [](const ModelUsage& row) -> const std::string& { return row.model; });
        window.projects.reserve(here.projects.size());
        for (auto& [name, project] : here.projects) {
            project.row.sessions = static_cast<int>(project.sessions.size());
            window.projects.push_back(std::move(project.row));
        }
        rank(window.projects, [](const ProjectUsage& row) -> const std::string& { return row.label; });
        std::stable_partition(window.projects.begin(), window.projects.end(),
                              [](const ProjectUsage& row) { return !row.label.empty(); });
    }
    out.overflow = acc.overflow;
    out.valid = true;
    return out;
}

}  // namespace burndot
