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
#include "sqlite_fields.hpp"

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
static_assert(Cost == Input + 5);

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

// The query for one generation, written for the columns its tables have. Empty when it has no messages.
std::string query_for(SqliteSource& reader, const Generation& g, std::string& error) {
    const std::vector<std::string> messages = reader.columns(g.messages, error);
    if (!has(messages, "id") || !has(messages, "session_id") || !has(messages, "data")) return {};
    const std::vector<std::string> sessions = reader.columns(g.sessions, error);
    const bool joined = has(sessions, "id");
    const std::string created = has(messages, "time_created") ? "m.time_created" : "NULL";
    const char* const paths[] = {"$.time.created",      g.model, g.provider, "$.tokens.input", "$.tokens.output",
                                 "$.tokens.reasoning", "$.tokens.cache.read", "$.tokens.cache.write", "$.cost"};
    std::string sql = "SELECT m.id, m.session_id, " + created + ", " + sqlite_json_fields("m.data", paths) + ", " +
                      (joined && has(sessions, "directory") ? "s.directory" : "NULL") + " FROM \"" + g.messages +
                      "\" AS m";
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
        const auto count = sqlite_count(row[Input + i]);
        if (!count) {
            ++tally.bad_count;
            return;
        }
        counts[i] = *count;
    }
    // A step that was cut off before its usage arrived has no tokens.
    if (std::none_of(std::begin(counts), std::end(counts), [](const auto& c) { return c.has_value(); })) return;
    const std::string provider = sqlite_text(row[Provider]);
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
    const std::string id = sqlite_text(row[Id]);
    record.session_id = sqlite_text(row[Session]);
    if (id.empty() || record.session_id.empty()) {
        ++tally.bad_count;
        return;
    }
    record.model = sqlite_text(row[Model]);
    if (record.model.empty()) record.model = "unknown";
    record.route_provider = provider;
    record.project = last_folder(sqlite_text(row[Dir]));
    record.timestamp_ms = fallback_ms;
    if (const auto created = sqlite_count(row[Created]); created && *created && **created > 0)
        record.timestamp_ms = **created;
    record.dedup_key = std::string(source_spec(source).key) + ":" + id;
    record.sequence = static_cast<std::int64_t>(result.records.size());
    result.records.push_back(std::move(record));
}

// The columns query_for selects, in its order, and the fields inside its JSON column.
enum Selected { SelectedId, SelectedSession, SelectedCreated, SelectedFields, SelectedDir, kSelected };
enum Field { FieldCreated, FieldModel, FieldProvider, FieldInput, kFields = FieldInput + 6 };

// A selected row in the Column layout add_row reads. The time is the row's time_created, else the JSON's
// time.created; a row whose data is not JSON has Valid 0.
std::vector<SqliteValue> columns_of(const std::vector<SqliteValue>& selected) {
    std::vector<SqliteValue> row(kColumns);
    if (selected.size() != kSelected) return {};
    row[Id] = selected[SelectedId];
    row[Session] = selected[SelectedSession];
    row[Dir] = selected[SelectedDir];
    const auto fields = sqlite_json_values(selected[SelectedFields], kFields);
    row[Valid] = SqliteValue::of(std::int64_t{fields ? 1 : 0});
    if (!fields) return row;
    row[Created] = selected[SelectedCreated].type != SqliteValue::Type::Null ? selected[SelectedCreated]
                                                                               : (*fields)[FieldCreated];
    row[Model] = (*fields)[FieldModel];
    row[Provider] = (*fields)[FieldProvider];
    for (int i = 0; i < 6; ++i) row[Input + i] = (*fields)[FieldInput + i];
    return row;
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
                add_row(columns_of(row), source, file.mtime_unix_ms, result, tally);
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
