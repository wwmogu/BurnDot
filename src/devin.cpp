// Devin CLI keeps every session in <data>/cli/sessions.db. Each step of a conversation is a message_nodes row
// (session_id, node_id, parent_node_id, chat_message), where chat_message is a JSON object. An assistant node
// carries its request's usage in chat_message.metadata:
//   {"request_id":"...","generation_model":"swe-2-high","created_at":"2026-12-01T08:00:01Z",
//    "metrics":{"input_tokens":100,"output_tokens":20,"cache_read_tokens":400,"cache_creation_tokens":null}}
// input_tokens excludes the cache, so the four counts are used as they are. Devin stores a retry of a request
// as a sibling node with the same request_id and the same metrics, so a request counts once; nodes off the
// main chain are other requests and count. The sessions table gives each session's working directory, its
// model (used when a node names none) and its times (used when a node has no time).
// Only these fields are read: SQLite's json_extract picks them out of chat_message inside the query, so
// message text, tool calls and prompts never reach BurnDot. Devin records no cost, so the price table is used.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/sqlite_value.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"
#include "sqlite_fields.hpp"

#include <algorithm>
#include <unordered_set>

namespace burndot {
namespace {

enum Column {
    Session,
    Node,
    Request,
    Model,
    Created,
    Input,
    Output,
    CacheRead,
    CacheWrite,
    Dir,
    SessionModel,
    LastActivity,
    SessionCreated
};
constexpr int kColumns = SessionCreated + 1;

bool has(const std::vector<std::string>& columns, std::string_view name) {
    return std::find(columns.begin(), columns.end(), name) != columns.end();
}

// One field of chat_message. The WHERE clause keeps only rows whose chat_message is JSON, so json_extract
// never fails the query.
std::string field(const char* path) { return std::string("json_extract(n.chat_message, '") + path + "')"; }

// The query for the columns this database has. Empty when message_nodes lacks a required column.
std::string query_for(SqliteSource& db, std::string& missing, std::string& error) {
    const std::vector<std::string> nodes = db.columns("message_nodes", error);
    for (const char* name : {"session_id", "node_id", "chat_message"}) {
        if (!has(nodes, name)) {
            missing = nodes.empty() ? "message_nodes table" : std::string("message_nodes.") + name;
            return {};
        }
    }
    const std::vector<std::string> sessions = db.columns("sessions", error);
    const bool joined = has(sessions, "id");
    const auto session = [&](const char* name) {
        return joined && has(sessions, name) ? std::string("s.\"") + name + "\"" : std::string("NULL");
    };
    std::string sql = "SELECT n.session_id, n.node_id, " + field("$.metadata.request_id") + ", " +
                      field("$.metadata.generation_model") + ", " + field("$.metadata.created_at") + ", " +
                      field("$.metadata.metrics.input_tokens") + ", " + field("$.metadata.metrics.output_tokens") +
                      ", " + field("$.metadata.metrics.cache_read_tokens") + ", " +
                      field("$.metadata.metrics.cache_creation_tokens") + ", " + session("working_directory") + ", " +
                      session("model") + ", " + session("last_activity_at") + ", " + session("created_at") +
                      " FROM message_nodes AS n";
    if (joined) sql += " LEFT JOIN sessions AS s ON s.id = n.session_id";
    sql +=
        " WHERE CASE WHEN json_valid(n.chat_message) THEN json_extract(n.chat_message, '$.role') = 'assistant'"
        " AND json_type(n.chat_message, '$.metadata.metrics') = 'object' ELSE 0 END ORDER BY n.session_id, n.node_id";
    return sql;
}

// A time: ISO text, or whole seconds or milliseconds since the epoch (below 1e10 is seconds).
std::optional<std::int64_t> time_of(const SqliteValue& value) {
    if (value.type == SqliteValue::Type::Text) {
        std::int64_t ms = 0;
        if (parse_timestamp_ms(sqlite_text(value), ms)) return ms;
        return std::nullopt;
    }
    const auto count = sqlite_count(value);
    if (!count || !*count || **count <= 0) return std::nullopt;
    const std::int64_t n = **count;
    return n < 10'000'000'000 ? n * 1000 : n;
}

struct Tally {
    int bad_count = 0;
    int bad_identity = 0;
};

void add_row(const std::vector<SqliteValue>& row, std::int64_t fallback_ms, ParseResult& result, Tally& tally,
             std::unordered_set<std::string>& seen) {
    if (row.size() != kColumns) return;
    std::int64_t counts[4] = {};
    for (int i = 0; i < 4; ++i) {
        const auto count = sqlite_count(row[Input + i]);
        if (!count) {
            ++tally.bad_count;
            return;
        }
        counts[i] = count->value_or(0);
    }
    std::int64_t sum = 0;
    for (const std::int64_t count : counts) {
        if (!checked_add(sum, count)) {
            ++tally.bad_count;
            return;
        }
    }
    if (sum == 0) return;
    const std::string session = sqlite_text(row[Session]);
    const auto node = sqlite_count(row[Node]);
    if (session.empty() || !node || !*node) {
        ++tally.bad_identity;
        return;
    }
    // A retry is a sibling node with the same request id and metrics: one record per request. A request id
    // names one model call, so it is the key across sessions; a node without one is keyed by its place.
    const std::string request = sqlite_text(row[Request]);
    std::string key = request.empty() ? "devin:node:" + session + '\x1f' + std::to_string(**node) : "devin:" + request;
    if (!seen.insert(key).second) return;
    UsageRecord record;
    record.source = Source::Devin;
    record.input_tokens = counts[0];
    record.output_tokens = counts[1];
    record.cache_read_tokens = counts[2];
    record.cache_creation_tokens = counts[3];
    record.session_id = session;
    record.model = sqlite_text(row[Model]);
    if (record.model.empty()) record.model = sqlite_text(row[SessionModel]);
    if (record.model.empty()) record.model = "unknown";
    record.timestamp_ms = fallback_ms;
    for (const Column column : {Created, LastActivity, SessionCreated}) {
        if (const auto ms = time_of(row[column])) {
            record.timestamp_ms = *ms;
            break;
        }
    }
    record.project = last_folder(sqlite_text(row[Dir]));
    record.dedup_key = std::move(key);
    record.sequence = static_cast<std::int64_t>(result.records.size());
    result.records.push_back(std::move(record));
}

}  // namespace

ParseResult read_devin_database(SqliteSource& db, const LogFile& file, std::string path) {
    ParseResult result;
    std::string missing;
    std::string error;
    const std::string sql = query_for(db, missing, error);
    if (sql.empty()) {
        result.unread = true;
        result.warnings.push_back({path, "The database has no " + missing, WarningKind::Skipped});
        return result;
    }
    Tally tally;
    std::unordered_set<std::string> seen;
    if (!db.query(
            sql,
            [&](const std::vector<SqliteValue>& row) {
                add_row(row, file.mtime_unix_ms, result, tally, seen);
                return true;
            },
            error)) {
        result.unread = true;
        result.records.clear();
        result.warnings.push_back({path, "Could not read the database: " + error, WarningKind::Skipped});
        return result;
    }
    if (tally.bad_count > 0)
        result.warnings.push_back(
            {path, std::to_string(tally.bad_count) + " request(s) have an unsupported token count, skipped",
             WarningKind::Skipped});
    if (tally.bad_identity > 0)
        result.warnings.push_back(
            {path, std::to_string(tally.bad_identity) + " request(s) have no session or node id, skipped",
             WarningKind::Skipped});
    return result;
}

std::vector<UsageRecord> dedup_devin(std::vector<UsageRecord> records) {
    std::unordered_set<std::string> seen;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source == Source::Devin && !record.dedup_key.empty() && !seen.insert(record.dedup_key).second)
            continue;
        kept.push_back(std::move(record));
    }
    return kept;
}

}  // namespace burndot
