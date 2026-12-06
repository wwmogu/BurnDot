// OpenClaw (formerly Clawdbot and Moltbot) writes each session as a JSONL transcript in its agents' sessions
// folders, one event per line, and since 2026.9 also keeps live sessions in each agent's
// agents/<agent>/agent/openclaw-agent.sqlite, table transcript_events (session_id, seq, event_json,
// created_at), one event per row. The events are the same in both:
//   {"type":"model_change","modelId":"gpt-5.2","provider":"openai"}           (also inside "data", and as
//                                                                              {"type":"custom","customType":
//                                                                              "model-snapshot","data":{...}})
//   {"type":"message","id":"e1","timestamp":"...","message":{"role":"assistant","model":"gpt-5.2",
//    "provider":"openai","timestamp":1769753935279,"usage":{"input":10,"output":20,"cacheRead":30,
//    "cacheWrite":40,"totalTokens":100,"cost":{"total":0.01}}}}
// Each assistant message with usage is one row. Its model is the message's own, else the last model change.
// input excludes the cache; a total above the parts is counted as unexplained tokens. The cost is
// OpenClaw's own. From the database only these fields are read, picked out of event_json by SQLite inside
// the query, so message text never reaches BurnDot. `openclaw doctor --fix` copies JSONL events into the
// database and leaves the JSONL file, so a JSONL row whose session, time, model and counts match a database
// row is that row's copy and is dropped (the database copy may carry a corrected cost).
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/sqlite_value.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"
#include "sqlite_fields.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace burndot {
namespace {

// The usage of one assistant message, as either store gives it.
struct Event {
    std::optional<std::int64_t> counts[5];  // input, output, cacheRead, cacheWrite, totalTokens
    std::optional<double> cost;
    std::string model;
    std::string provider;
    std::optional<std::int64_t> time_ms;
    std::string id;
};

// The model state of one session's transcript.
struct Current {
    std::string model;
    std::string provider;
};

std::string join_key(const UsageRecord& record) {
    return record.session_id + '\x1f' + std::to_string(record.timestamp_ms) + '\x1f' + record.model + '\x1f' +
           std::to_string(record.input_tokens) + '\x1f' + std::to_string(record.output_tokens) + '\x1f' +
           std::to_string(record.cache_creation_tokens) + '\x1f' + std::to_string(record.cache_read_tokens) + '\x1f' +
           std::to_string(record.unexplained_tokens);
}

std::string cost_text(const UsageRecord& record) {
    if (!record.stored_cost_usd) return "-";
    char buffer[40];
    std::snprintf(buffer, sizeof buffer, "%.17g", *record.stored_cost_usd);
    return buffer;
}

// 1 = a row, 0 = nothing to count, -1 = counts that do not add up in 64 bits.
int make_record(const Event& event, const std::string& session, const Current& current, std::int64_t fallback_ms,
                bool from_database, UsageRecord& record) {
    record.source = Source::OpenClaw;
    record.session_id = session;
    record.input_tokens = event.counts[0].value_or(0);
    record.output_tokens = event.counts[1].value_or(0);
    record.cache_read_tokens = event.counts[2].value_or(0);
    record.cache_creation_tokens = event.counts[3].value_or(0);
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens) || !checked_add(sum, record.output_tokens) ||
        !checked_add(sum, record.cache_read_tokens) || !checked_add(sum, record.cache_creation_tokens))
        return -1;
    const std::int64_t total = std::max(sum, event.counts[4].value_or(0));
    if (total == 0) return 0;
    record.unexplained_tokens = total - sum;
    if (event.cost && std::isfinite(*event.cost) && *event.cost >= 0) record.stored_cost_usd = event.cost;
    record.model = !event.model.empty() ? event.model : !current.model.empty() ? current.model : "unknown";
    record.route_provider = !event.provider.empty() ? event.provider : current.provider;
    record.timestamp_ms = event.time_ms.value_or(fallback_ms);
    // The join key finds a database row's JSONL copy; the dedup key keeps one row per event.
    record.fingerprint = join_key(record);
    if (from_database && !event.id.empty())
        record.dedup_key = "openclaw:db:" + session + '\x1f' + event.id;
    else
        record.dedup_key = std::string(from_database ? "openclaw:db:" : "openclaw:log:") + record.fingerprint + '\x1f' +
                           cost_text(record);
    return 1;
}

std::optional<std::int64_t> time_of_json(yyjson_val* value) {
    if (!value) return std::nullopt;
    if (auto ms = jint(value); ms && *ms > 0) return ms;
    if (yyjson_is_str(value)) {
        std::int64_t parsed = 0;
        if (parse_timestamp_ms(yyjson_get_str(value), parsed)) return parsed;
    }
    return std::nullopt;
}

std::string str_or_empty(const char* text) { return text ? text : ""; }

// A model change event: its fields, at the top level or inside "data".
bool model_change(yyjson_val* root, Current& current) {
    const std::string type = str_or_empty(jstr(root, "type"));
    const bool snapshot = type == "custom" && str_or_empty(jstr(root, "customType")) == "model-snapshot";
    if (type != "model_change" && !snapshot) return false;
    yyjson_val* source = jobj(root, "data");
    if (!source || !yyjson_is_obj(source)) source = root;
    std::string model = str_or_empty(jstr(source, "modelId"));
    if (model.empty()) model = str_or_empty(jstr(source, "model"));
    const std::string provider = str_or_empty(jstr(source, "provider"));
    if (!model.empty()) current.model = model;
    if (!provider.empty()) current.provider = provider;
    return true;
}

}  // namespace

ParseResult parse_openclaw_jsonl(std::string_view text, std::string session_id, std::string path,
                                 std::int64_t fallback_ms) {
    ParseResult result;
    const bool closed = text.empty() || text.back() == '\n' || text.back() == '\r';
    int last_line = 0;
    for_each_line(text, [&](int, std::string_view) { ++last_line; });
    Current current;
    for_each_line(text, [&](int line, std::string_view row) {
        // Only lines that can matter are parsed.
        if (row.find("\"usage\"") == std::string_view::npos && row.find("model_change") == std::string_view::npos &&
            row.find("model-snapshot") == std::string_view::npos)
            return;
        YyDoc doc = parse_json(row);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) {
            const bool torn = !closed && line == last_line;
            const char* why = torn ? "Torn last line was skipped" : "Line is not a JSON object";
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": " + why, torn ? WarningKind::Skipped : WarningKind::Info});
            return;
        }
        if (model_change(root, current)) return;
        if (str_or_empty(jstr(root, "type")) != "message") return;
        yyjson_val* message = jobj(root, "message");
        if (!message || !yyjson_is_obj(message) || str_or_empty(jstr(message, "role")) != "assistant") return;
        yyjson_val* usage = jobj(message, "usage");
        if (!usage || !yyjson_is_obj(usage)) return;
        if (!named_counts_ok(usage, {"input", "output", "cacheRead", "cacheWrite", "totalTokens"})) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": unsupported token count", WarningKind::Skipped});
            return;
        }
        Event event;
        const char* keys[5] = {"input", "output", "cacheRead", "cacheWrite", "totalTokens"};
        for (int i = 0; i < 5; ++i)
            if (auto count = jint_key(usage, keys[i])) event.counts[i] = nonneg(count);
        if (yyjson_val* cost = jobj(usage, "cost"); cost && yyjson_is_obj(cost)) event.cost = jreal_key(cost, "total");
        event.model = str_or_empty(jstr(message, "modelId"));
        if (event.model.empty()) event.model = str_or_empty(jstr(message, "model"));
        event.provider = str_or_empty(jstr(message, "provider"));
        event.time_ms = time_of_json(jobj(message, "timestamp"));
        if (!event.time_ms) event.time_ms = time_of_json(jobj(root, "timestamp"));
        UsageRecord record;
        const int made = make_record(event, session_id, current, fallback_ms, false, record);
        if (made < 0)
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": token total overflowed", WarningKind::Skipped});
        if (made <= 0) return;
        record.sequence = static_cast<std::int64_t>(result.records.size());
        result.records.push_back(std::move(record));
    });
    return result;
}

namespace {

enum Column {
    Session,
    Valid,
    Type,
    CustomType,
    Role,
    Input,
    Output,
    CacheRead,
    CacheWrite,
    Total,
    Cost,
    MessageModelId,
    MessageModel,
    MessageProvider,
    MessageTime,
    EventTime,
    DataModelId,
    DataModel,
    DataProvider,
    TopModelId,
    TopModel,
    TopProvider,
    EventId,
    Created
};
constexpr int kColumns = Created + 1;

const char* const kPaths[] = {"$.type",
                              "$.customType",
                              "$.message.role",
                              "$.message.usage.input",
                              "$.message.usage.output",
                              "$.message.usage.cacheRead",
                              "$.message.usage.cacheWrite",
                              "$.message.usage.totalTokens",
                              "$.message.usage.cost.total",
                              "$.message.modelId",
                              "$.message.model",
                              "$.message.provider",
                              "$.message.timestamp",
                              "$.timestamp",
                              "$.data.modelId",
                              "$.data.model",
                              "$.data.provider",
                              "$.modelId",
                              "$.model",
                              "$.provider",
                              "$.id"};
static_assert(std::size(kPaths) == EventId - Type + 1);

// A selected row (session_id, the kPaths fields as one JSON array, created_at) in the Column layout. A row
// whose event_json is not JSON has Valid 0.
std::vector<SqliteValue> columns_of(const std::vector<SqliteValue>& selected) {
    if (selected.size() != 3) return {};
    std::vector<SqliteValue> row(kColumns);
    row[Session] = selected[0];
    row[Created] = selected[2];
    const auto fields = sqlite_json_values(selected[1], std::size(kPaths));
    row[Valid] = SqliteValue::of(std::int64_t{fields ? 1 : 0});
    if (fields)
        for (std::size_t i = 0; i < fields->size(); ++i) row[Type + i] = std::move((*fields)[i]);
    return row;
}

std::optional<std::int64_t> time_of_value(const SqliteValue& value) {
    if (value.type == SqliteValue::Type::Integer && value.integer > 0) return value.integer;
    if (value.type == SqliteValue::Type::Real && std::isfinite(value.real) && value.real > 0 && value.real < 9.0e15)
        return static_cast<std::int64_t>(value.real);
    if (value.type == SqliteValue::Type::Text) {
        std::int64_t parsed = 0;
        if (parse_timestamp_ms(value.text, parsed)) return parsed;
    }
    return std::nullopt;
}

std::optional<double> money_of(const SqliteValue& value) {
    if (value.type == SqliteValue::Type::Integer) return static_cast<double>(value.integer);
    if (value.type == SqliteValue::Type::Real) return value.real;
    return std::nullopt;
}

}  // namespace

ParseResult read_openclaw_database(SqliteSource& db, const LogFile& file, std::string path) {
    ParseResult result;
    std::string error;
    const std::vector<std::string> columns = db.columns("transcript_events", error);
    const auto has = [&](const char* name) { return std::find(columns.begin(), columns.end(), name) != columns.end(); };
    if (!has("session_id") || !has("event_json")) {
        result.unread = true;
        result.warnings.push_back({path, "The database has no transcript_events table", WarningKind::Skipped});
        return result;
    }
    std::string sql = "SELECT session_id, " + sqlite_json_fields("event_json", kPaths);
    sql += std::string(", ") + (has("created_at") ? "created_at" : "NULL") + " FROM transcript_events";
    sql +=
        " WHERE CASE WHEN json_valid(event_json) THEN json_extract(event_json, '$.type') IN"
        " ('message', 'model_change', 'custom') ELSE 1 END";
    sql += std::string(" ORDER BY session_id") + (has("seq") ? ", seq" : "");

    std::string session;
    Current current;
    int not_json = 0;
    int bad_count = 0;
    const bool ok = db.query(
        sql,
        [&](const std::vector<SqliteValue>& selected) {
            const std::vector<SqliteValue> row = columns_of(selected);
            if (row.size() != kColumns) return true;
            const std::string id = sqlite_text(row[Session]);
            if (id != session) {
                session = id;
                current = {};
            }
            if (row[Valid].type != SqliteValue::Type::Integer || row[Valid].integer == 0) {
                ++not_json;
                return true;
            }
            const std::string type = sqlite_text(row[Type]);
            if (type == "model_change" || (type == "custom" && sqlite_text(row[CustomType]) == "model-snapshot")) {
                // Inside "data" when it is there, else at the top level.
                const bool data = !sqlite_text(row[DataModelId]).empty() || !sqlite_text(row[DataModel]).empty() ||
                                  !sqlite_text(row[DataProvider]).empty();
                std::string model = sqlite_text(row[data ? DataModelId : TopModelId]);
                if (model.empty()) model = sqlite_text(row[data ? DataModel : TopModel]);
                const std::string provider = sqlite_text(row[data ? DataProvider : TopProvider]);
                if (!model.empty()) current.model = model;
                if (!provider.empty()) current.provider = provider;
                return true;
            }
            if (type != "message" || sqlite_text(row[Role]) != "assistant") return true;
            Event event;
            bool any = false;
            for (int i = 0; i < 5; ++i) {
                const auto count = sqlite_count(row[Input + i]);
                if (!count) {
                    ++bad_count;
                    return true;
                }
                event.counts[i] = *count;
                any = any || count->has_value();
            }
            if (!any) return true;
            event.cost = money_of(row[Cost]);
            event.model = sqlite_text(row[MessageModelId]);
            if (event.model.empty()) event.model = sqlite_text(row[MessageModel]);
            event.provider = sqlite_text(row[MessageProvider]);
            event.time_ms = time_of_value(row[MessageTime]);
            if (!event.time_ms) event.time_ms = time_of_value(row[EventTime]);
            if (!event.time_ms) event.time_ms = time_of_value(row[Created]);
            event.id = sqlite_text(row[EventId]);
            if (session.empty()) {
                ++bad_count;
                return true;
            }
            UsageRecord record;
            const int made = make_record(event, session, current, file.mtime_unix_ms, true, record);
            if (made < 0) ++bad_count;
            if (made <= 0) return true;
            record.sequence = static_cast<std::int64_t>(result.records.size());
            result.records.push_back(std::move(record));
            return true;
        },
        error);
    if (!ok) {
        result.unread = true;
        result.records.clear();
        result.warnings.push_back({path, "Could not read the database: " + error, WarningKind::Skipped});
        return result;
    }
    if (not_json > 0)
        result.warnings.push_back(
            {path, std::to_string(not_json) + " event(s) are not valid JSON, skipped", WarningKind::Skipped});
    if (bad_count > 0)
        result.warnings.push_back(
            {path, std::to_string(bad_count) + " event(s) have an unsupported token count or no session, skipped",
             WarningKind::Skipped});
    return result;
}

std::vector<UsageRecord> dedup_openclaw(std::vector<UsageRecord> records) {
    const auto from_database = [](const UsageRecord& record) {
        return record.source == Source::OpenClaw && record.dedup_key.starts_with("openclaw:db:");
    };
    // Database rows first: one per event, and their join keys.
    std::unordered_set<std::string> seen;
    std::unordered_set<std::string> in_database;
    for (const auto& record : records)
        if (from_database(record) && seen.insert(record.dedup_key).second) in_database.insert(record.fingerprint);
    seen.clear();
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::OpenClaw || record.dedup_key.empty()) {
            kept.push_back(std::move(record));
            continue;
        }
        if (!from_database(record) && in_database.count(record.fingerprint)) continue;
        if (!seen.insert(record.dedup_key).second) continue;
        kept.push_back(std::move(record));
    }
    return kept;
}

}  // namespace burndot
