// OpenCode keeps its sessions in <data>/opencode.db (and opencode-<channel>.db for other release channels).
// Two generations of tables can hold the same messages:
//   - session_message (current): id, session_id, type ("assistant", "compaction", "user", ...), time_created
//     (ms), and data, a JSON object whose assistant and compaction rows carry
//     {"model":{"id":"claude-sonnet-4-5","providerID":"anthropic"},"cost":0.01,
//      "tokens":{"input":10,"output":20,"reasoning":5,"cache":{"read":30,"write":40}}}.
//     session_v2 holds each session's working directory. A fork copies its parent's rows with new ids and the
//     original time_created, so a fork's rows created before the fork itself are copies and are left out
//     (the rule OpenCode's own usage stats use).
//   - message (older): id, session_id, time_created, and data with role, modelID, providerID, cost and the
//     same tokens object. session holds the directory. OpenCode copies these into session_message under the
//     same ids when it migrates; the old table stays.
// input excludes the cache and output excludes reasoning, so reasoning is added to output (and kept as its
// reasoning subset). cost is OpenCode's own figure, a provider's charge or its price-list estimate.
// Only these fields are read: SQLite's json_extract picks them out of data inside the query, so message text,
// tool calls and the rest of data never reach BurnDot. Rows that ran through the claude-agent provider are
// Claude Code sessions, which Claude Code also logs for the Claude source, so they are not counted here.
// Kilo CLI is a fork of OpenCode: its kilo.db has the older tables only, read the same way.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/sqlite_value.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace burndot {
namespace {

enum Column {
    Id,
    Session,
    Created,
    Valid,
    Model,
    Provider,
    Input,
    Output,
    Reasoning,
    CacheRead,
    CacheWrite,
    Cost,
    Dir
};
constexpr int kColumns = Dir + 1;

// One generation of OpenCode's tables, and where its fields live.
struct Generation {
    const char* messages;
    const char* sessions;
    const char* model;
    const char* provider;
};
constexpr Generation kCurrent{"session_message", "session_v2", "$.model.id", "$.model.providerID"};
constexpr Generation kOlder{"message", "session", "$.modelID", "$.providerID"};

bool has(const std::vector<std::string>& columns, std::string_view name) {
    return std::find(columns.begin(), columns.end(), name) != columns.end();
}

// One field of a message's data. json_extract fails the whole query on text that is not JSON, so such a row
// reads NULL here and is reported from its Valid column instead.
std::string field(const char* path) {
    return std::string("CASE WHEN json_valid(m.data) THEN json_extract(m.data, '") + path + "') END";
}

// The query for one generation, written for the columns its tables have. Empty when it has no messages.
std::string query_for(SqliteSource& reader, const Generation& g, std::string& error) {
    const std::vector<std::string> messages = reader.columns(g.messages, error);
    if (!has(messages, "id") || !has(messages, "session_id") || !has(messages, "data")) return {};
    const std::vector<std::string> sessions = reader.columns(g.sessions, error);
    const bool joined = has(sessions, "id");
    const std::string created = has(messages, "time_created") ? "m.time_created" : "NULL";
    std::string sql = "SELECT m.id, m.session_id, COALESCE(" + created + ", " + field("$.time.created") +
                      "), json_valid(m.data), " + field(g.model) + ", " + field(g.provider) + ", " +
                      field("$.tokens.input") + ", " + field("$.tokens.output") + ", " + field("$.tokens.reasoning") +
                      ", " + field("$.tokens.cache.read") + ", " + field("$.tokens.cache.write") + ", " +
                      field("$.cost") + ", " + (joined && has(sessions, "directory") ? "s.directory" : "NULL") +
                      " FROM \"" + g.messages + "\" AS m";
    if (joined) sql += std::string(" LEFT JOIN \"") + g.sessions + "\" AS s ON s.id = m.session_id";
    if (has(messages, "type")) {
        sql += " WHERE m.type IN ('assistant', 'compaction')";
    } else {
        // Rows that are not JSON are kept so that they can be reported.
        sql += " WHERE CASE WHEN json_valid(m.data) THEN json_extract(m.data, '$.role') = 'assistant' ELSE 1 END";
    }
    if (joined && has(sessions, "fork_session_id") && has(sessions, "time_created") && created != "NULL")
        sql += " AND (s.fork_session_id IS NULL OR m.time_created >= s.time_created)";
    return sql;
}

// A token count: a non-negative whole number, or absent. A negative count reads as 0.
std::optional<std::optional<std::int64_t>> count_of(const SqliteValue& value) {
    using Count = std::optional<std::int64_t>;
    switch (value.type) {
        case SqliteValue::Type::Null:
            return Count{};
        case SqliteValue::Type::Integer:
            return Count{std::max<std::int64_t>(value.integer, 0)};
        case SqliteValue::Type::Real:
            if (!std::isfinite(value.real) || value.real != std::floor(value.real) || value.real > 9.0e15)
                return std::nullopt;
            return Count{value.real < 0 ? 0 : static_cast<std::int64_t>(value.real)};
        case SqliteValue::Type::Text:
            return std::nullopt;
    }
    return std::nullopt;
}

std::optional<double> money_of(const SqliteValue& value) {
    double amount = 0;
    if (value.type == SqliteValue::Type::Integer)
        amount = static_cast<double>(value.integer);
    else if (value.type == SqliteValue::Type::Real)
        amount = value.real;
    else
        return std::nullopt;
    if (!std::isfinite(amount) || amount < 0) return std::nullopt;
    return amount;
}

std::string text_of(const SqliteValue& value) {
    if (value.type != SqliteValue::Type::Text) return {};
    const auto first = value.text.find_first_not_of(" \t");
    if (first == std::string::npos) return {};
    return value.text.substr(first, value.text.find_last_not_of(" \t") - first + 1);
}

std::string last_part(const std::string& folder) {
    std::string trimmed = folder;
    while (trimmed.size() > 1 && (trimmed.back() == '/' || trimmed.back() == '\\')) trimmed.pop_back();
    const auto slash = trimmed.find_last_of("/\\");
    return slash == std::string::npos ? trimmed : trimmed.substr(slash + 1);
}

struct Tally {
    int not_json = 0;
    int bad_count = 0;
    int claude_agent = 0;
};

void add_row(const std::vector<SqliteValue>& row, Source source, std::int64_t fallback_ms, ParseResult& result,
             Tally& tally) {
    if (row.size() != kColumns) return;
    if (row[Valid].type != SqliteValue::Type::Integer || row[Valid].integer == 0) {
        ++tally.not_json;
        return;
    }
    std::optional<std::int64_t> counts[5];
    for (int i = 0; i < 5; ++i) {
        const auto count = count_of(row[Input + i]);
        if (!count) {
            ++tally.bad_count;
            return;
        }
        counts[i] = *count;
    }
    // A step that was cut off before its usage arrived has no tokens.
    if (std::none_of(std::begin(counts), std::end(counts), [](const auto& c) { return c.has_value(); })) return;
    const std::string provider = text_of(row[Provider]);
    if (provider == "claude-agent") {
        ++tally.claude_agent;
        return;
    }
    UsageRecord record;
    record.source = source;
    record.input_tokens = counts[0].value_or(0);
    record.reasoning_tokens = counts[2].value_or(0);
    record.output_tokens = counts[1].value_or(0);
    record.cache_read_tokens = counts[3].value_or(0);
    record.cache_creation_tokens = counts[4].value_or(0);
    std::int64_t sum = 0;
    if (!checked_add(record.output_tokens, record.reasoning_tokens) || !checked_add(sum, record.input_tokens) ||
        !checked_add(sum, record.output_tokens) || !checked_add(sum, record.cache_read_tokens) ||
        !checked_add(sum, record.cache_creation_tokens)) {
        ++tally.bad_count;
        return;
    }
    record.stored_cost_usd = money_of(row[Cost]);
    if (sum == 0 && record.stored_cost_usd.value_or(0) == 0) return;
    const std::string id = text_of(row[Id]);
    record.session_id = text_of(row[Session]);
    if (id.empty() || record.session_id.empty()) {
        ++tally.bad_count;
        return;
    }
    record.model = text_of(row[Model]);
    if (record.model.empty()) record.model = "unknown";
    record.route_provider = provider;
    record.project = last_part(text_of(row[Dir]));
    record.timestamp_ms = fallback_ms;
    if (const auto created = count_of(row[Created]); created && *created && **created > 0)
        record.timestamp_ms = **created;
    record.dedup_key = std::string(source_spec(source).key) + ":" + id;
    record.sequence = static_cast<std::int64_t>(result.records.size());
    result.records.push_back(std::move(record));
}

ParseResult read_family(SqliteSource& reader, Source source, const LogFile& file, std::string path) {
    ParseResult result;
    Tally tally;
    bool any = false;
    // The older table first: when both hold a message, the first copy is kept (dedup_opencode).
    for (const Generation* g : {&kOlder, &kCurrent}) {
        std::string error;
        const std::string sql = query_for(reader, *g, error);
        if (sql.empty()) continue;
        any = true;
        const bool ok = reader.query(
            sql,
            [&](const std::vector<SqliteValue>& row) {
                add_row(row, source, file.mtime_unix_ms, result, tally);
                return true;
            },
            error);
        if (!ok) {
            result.warnings.push_back(
                {path, std::string("Could not read the ") + g->messages + " table: " + error, WarningKind::Skipped});
        }
    }
    if (!any) {
        result.unread = true;
        result.warnings.push_back({path, "The database has no message table", WarningKind::Skipped});
        return result;
    }
    if (tally.not_json > 0)
        result.warnings.push_back(
            {path, std::to_string(tally.not_json) + " message(s) are not valid JSON, skipped", WarningKind::Skipped});
    if (tally.bad_count > 0)
        result.warnings.push_back(
            {path, std::to_string(tally.bad_count) + " message(s) have an unsupported token count or id, skipped",
             WarningKind::Skipped});
    if (tally.claude_agent > 0)
        result.warnings.push_back({path,
                                   std::to_string(tally.claude_agent) +
                                       " message(s) ran through Claude Code, whose own log the Claude source reads; "
                                       "not counted here",
                                   WarningKind::Info});
    return result;
}

std::vector<UsageRecord> dedup_by_message(std::vector<UsageRecord> records, Source source) {
    std::unordered_set<std::string> seen;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source == source && !record.dedup_key.empty() && !seen.insert(record.dedup_key).second) continue;
        kept.push_back(std::move(record));
    }
    return kept;
}

}  // namespace

ParseResult read_opencode_database(SqliteSource& db, const LogFile& file, std::string path) {
    return read_family(db, Source::OpenCode, file, std::move(path));
}

ParseResult read_kilo_database(SqliteSource& db, const LogFile& file, std::string path) {
    return read_family(db, Source::Kilo, file, std::move(path));
}

std::vector<UsageRecord> dedup_opencode(std::vector<UsageRecord> records) {
    return dedup_by_message(std::move(records), Source::OpenCode);
}

std::vector<UsageRecord> dedup_kilo(std::vector<UsageRecord> records) {
    return dedup_by_message(std::move(records), Source::Kilo);
}

}  // namespace burndot
