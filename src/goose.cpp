// Goose keeps one row per session in the sessions table of <data>/sessions/sessions.db, with the session's
// token totals:
//   id, model_config_json ({"model_name":"claude-sonnet-4-5",...}), provider_name, created_at
//   ("2026-11-20 01:00:00", UTC), working_dir, input_tokens, output_tokens, total_tokens, and the same three
//   as accumulated_* (summed over the whole session, also across context compactions). Since schema v14
//   also cache_read_tokens and cache_write_tokens, plain and accumulated_*.
// The accumulated counts are read when present, the plain ones otherwise, each with its own cache counts.
// Goose's input_tokens is the whole prompt, cache reads and writes included, so the cache counts are taken
// out of input. Older databases have no cache counts: their input is priced as fresh input. A total above
// input + output is counted as unexplained tokens (in the total, not priced). A whole session is one row,
// dated when it started. The project is the last part of the working folder. Messages, names, recipes and
// anything else in the database are never read.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/sqlite_value.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <cmath>
#include <unordered_map>

namespace burndot {
namespace {

enum Column {
    Id,
    ModelConfig,
    Provider,
    CreatedAt,
    WorkingDir,
    Input,
    Output,
    Total,
    AccumulatedInput,
    AccumulatedOutput,
    AccumulatedTotal,
    CacheRead,
    CacheWrite,
    AccumulatedCacheRead,
    AccumulatedCacheWrite
};

constexpr int kCounts = AccumulatedCacheWrite - Input + 1;

// A token count: a non-negative integer, or absent. A REAL holding a whole number is accepted too.
std::optional<std::optional<std::int64_t>> count_of(const SqliteValue& value) {
    using Count = std::optional<std::int64_t>;
    switch (value.type) {
        case SqliteValue::Type::Null:
            return Count{};
        case SqliteValue::Type::Integer:
            return Count{value.integer < 0 ? 0 : value.integer};
        case SqliteValue::Type::Real:
            if (!std::isfinite(value.real) || value.real != std::floor(value.real) || value.real > 9.0e15)
                return std::nullopt;
            return Count{value.real < 0 ? 0 : static_cast<std::int64_t>(value.real)};
        case SqliteValue::Type::Text:
            return std::nullopt;
    }
    return std::nullopt;
}

std::string text_of(const SqliteValue& value) {
    if (value.type != SqliteValue::Type::Text) return {};
    const auto first = value.text.find_first_not_of(" \t");
    if (first == std::string::npos) return {};
    const auto last = value.text.find_last_not_of(" \t");
    return value.text.substr(first, last - first + 1);
}

std::string model_of(const std::string& config) {
    if (config.empty()) return "unknown";
    YyDoc doc = parse_json(config);
    const char* name = jstr(doc.root(), "model_name");
    if (!name) return "unknown";
    std::string model = name;
    const auto first = model.find_first_not_of(" \t");
    if (first == std::string::npos) return "unknown";
    return model.substr(first, model.find_last_not_of(" \t") - first + 1);
}

// SQLite's CURRENT_TIMESTAMP ("2026-11-20 01:00:00", UTC) or RFC 3339.
bool time_of(std::string text, std::int64_t& out) {
    if (text.size() > 10 && text[10] == ' ') text[10] = 'T';
    if (parse_timestamp_ms(text, out)) return true;
    return parse_timestamp_ms(text + "Z", out);
}

std::string last_part(const std::string& folder) {
    std::string trimmed = folder;
    while (trimmed.size() > 1 && (trimmed.back() == '/' || trimmed.back() == '\\')) trimmed.pop_back();
    const auto slash = trimmed.find_last_of("/\\");
    return slash == std::string::npos ? trimmed : trimmed.substr(slash + 1);
}

std::optional<std::int64_t> billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    for (const std::int64_t part :
         {record.input_tokens, record.output_tokens, record.cache_read_tokens, record.cache_creation_tokens})
        if (!checked_add(sum, part)) return std::nullopt;
    return sum;
}

}  // namespace

const char* const kGooseColumns[] = {"id",
                                     "model_config_json",
                                     "provider_name",
                                     "created_at",
                                     "working_dir",
                                     "input_tokens",
                                     "output_tokens",
                                     "total_tokens",
                                     "accumulated_input_tokens",
                                     "accumulated_output_tokens",
                                     "accumulated_total_tokens",
                                     "cache_read_tokens",
                                     "cache_write_tokens",
                                     "accumulated_cache_read_tokens",
                                     "accumulated_cache_write_tokens"};
static_assert(std::size(kGooseColumns) == AccumulatedCacheWrite + 1);

std::span<const char* const> goose_columns() { return kGooseColumns; }

ParseResult parse_goose_sessions(const std::vector<std::vector<SqliteValue>>& rows, std::string path,
                                 std::int64_t fallback_ms) {
    ParseResult result;
    int index = 0;
    int over_input = 0;
    for (const auto& row : rows) {
        ++index;
        if (row.size() != std::size(kGooseColumns)) continue;
        const std::string where = "Session " + std::to_string(index) + ": ";
        std::optional<std::int64_t> counts[kCounts];
        bool ok = true;
        for (int i = 0; i < kCounts; ++i) {
            const auto count = count_of(row[Input + i]);
            if (!count)
                ok = false;
            else
                counts[i] = *count;
        }
        if (!ok) {
            result.warnings.push_back({path, where + "unsupported token count", WarningKind::Skipped});
            continue;
        }
        // The accumulated counts cover the whole session; older databases only have the plain ones.
        const bool accumulated = counts[3] || counts[4] || counts[5];
        const int base = accumulated ? 3 : 0;
        const int cache = (accumulated ? AccumulatedCacheRead : CacheRead) - Input;
        UsageRecord record;
        record.source = Source::Goose;
        record.input_tokens = counts[base].value_or(0);
        record.output_tokens = counts[base + 1].value_or(0);
        record.cache_read_tokens = counts[cache].value_or(0);
        record.cache_creation_tokens = counts[cache + 1].value_or(0);
        const std::int64_t total = counts[base + 2].value_or(0);
        // Input includes the cache. A row whose cache is larger than its input is counted as reported.
        if (std::int64_t cached = 0; checked_add(cached, record.cache_read_tokens) &&
                                     checked_add(cached, record.cache_creation_tokens) && cached > 0) {
            if (cached <= record.input_tokens)
                record.input_tokens -= cached;
            else
                ++over_input;
        }
        const auto counted = billable(record);
        if (!counted) {
            result.warnings.push_back({path, where + "token total overflowed", WarningKind::Skipped});
            continue;
        }
        if (total > *counted) record.unexplained_tokens = total - *counted;
        if (*counted == 0 && record.unexplained_tokens == 0) continue;
        record.session_id = text_of(row[Id]);
        if (record.session_id.empty()) {
            result.warnings.push_back({path, where + "session has no id", WarningKind::Skipped});
            continue;
        }
        record.model = model_of(text_of(row[ModelConfig]));
        record.route_provider = text_of(row[Provider]);
        record.project = last_part(text_of(row[WorkingDir]));
        record.timestamp_ms = fallback_ms;
        if (std::int64_t started = 0; time_of(text_of(row[CreatedAt]), started)) record.timestamp_ms = started;
        record.dedup_key = "goose:" + record.session_id;
        record.sequence = static_cast<std::int64_t>(result.records.size());
        result.records.push_back(std::move(record));
    }
    if (over_input > 0)
        result.warnings.push_back(
            {path, std::to_string(over_input) + " session(s) log more cached tokens than input; counted as reported",
             WarningKind::Info});
    return result;
}

// The same sessions.db can be reached through two configured roots. Each session counts once; the copy
// with more tokens wins, since its totals were read later.
std::vector<UsageRecord> dedup_goose(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Goose || record.dedup_key.empty()) {
            kept.push_back(std::move(record));
            continue;
        }
        auto found = index.find(record.dedup_key);
        if (found == index.end()) {
            index.emplace(record.dedup_key, kept.size());
            kept.push_back(std::move(record));
            continue;
        }
        UsageRecord& prior = kept[found->second];
        const std::int64_t mine = billable(record).value_or(0) + record.unexplained_tokens;
        const std::int64_t theirs = billable(prior).value_or(0) + prior.unexplained_tokens;
        if (mine > theirs) prior = std::move(record);
    }
    return kept;
}

}  // namespace burndot
