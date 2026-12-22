// MiniMax Code (the mcode CLI and the desktop app) keeps its runtime state in <MINIMAX_DATA_DIR or
// ~/.minimax>/v2/sqlite/runtime-state.sqlite. Its local_runtime_token_usage table has one row per model call:
// session_id, model ("provider/model"; a provider the user added is "custom_provider:<name>/model"), ts in ms,
// input_tokens, output_tokens, reasoning_tokens, cache_read_tokens, cache_write_tokens. local_runtime_sessions
// has each session's workspace_dir. Input excludes the cache. Output already includes the reasoning, so the
// reasoning count is added only when it is larger than output and so cannot be part of it. The logged cost is 0
// for a provider MiniMax has no price for, so the price table is used. Only those columns are read, never
// messages, titles or the raw column.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/sqlite_value.hpp"

#include "sqlite_fields.hpp"

#include <algorithm>
#include <string>
#include <unordered_set>

namespace burndot {
namespace {

enum Column { Id, Session, Time, Model, Input, Output, Reasoning, CacheRead, CacheWrite, Dir };
constexpr int kColumns = Dir + 1;

bool has(const std::vector<std::string>& columns, std::string_view name) {
    return std::find(columns.begin(), columns.end(), name) != columns.end();
}

// The query for the columns this database has. Empty when a required column is missing.
std::string query_for(SqliteSource& db, std::string& missing, std::string& error) {
    const std::vector<std::string> usage = db.columns("local_runtime_token_usage", error);
    for (const char* name : {"id", "session_id", "ts", "model", "input_tokens", "output_tokens"}) {
        if (!has(usage, name)) {
            missing = usage.empty() ? "local_runtime_token_usage table"
                                    : std::string("local_runtime_token_usage.") + name;
            return {};
        }
    }
    const auto optional = [&](const char* name) {
        return has(usage, name) ? std::string("u.\"") + name + "\"" : std::string("NULL");
    };
    const std::vector<std::string> sessions = db.columns("local_runtime_sessions", error);
    const bool joined = has(sessions, "session_id") && has(sessions, "workspace_dir");
    std::string sql = "SELECT u.id, u.session_id, u.ts, u.model, u.input_tokens, u.output_tokens, " +
                      optional("reasoning_tokens") + ", " + optional("cache_read_tokens") + ", " +
                      optional("cache_write_tokens") + ", " + (joined ? "s.workspace_dir" : "NULL") +
                      " FROM local_runtime_token_usage AS u";
    if (joined) sql += " LEFT JOIN local_runtime_sessions AS s ON s.session_id = u.session_id";
    return sql + " ORDER BY u.id";
}

// "custom_provider:deepseek/deepseek-flash" is provider "deepseek", model "deepseek-flash". The model may hold
// more slashes ("openrouter/anthropic/claude-opus-5.5").
void set_model(UsageRecord& record, const std::string& logged) {
    std::string_view model = logged;
    if (const auto slash = model.find('/'); slash != std::string_view::npos) {
        std::string_view provider = model.substr(0, slash);
        constexpr std::string_view kCustom = "custom_provider:";
        if (provider.starts_with(kCustom)) provider.remove_prefix(kCustom.size());
        record.route_provider = std::string(provider);
        model.remove_prefix(slash + 1);
    }
    record.model = model.empty() ? "unknown" : std::string(model);
}

struct Tally {
    int bad_count = 0;
    int bad_identity = 0;
};

void add_row(const std::vector<SqliteValue>& row, std::int64_t fallback_ms, ParseResult& result, Tally& tally) {
    if (row.size() != kColumns) return;
    std::int64_t counts[5] = {};
    for (int i = 0; i < 5; ++i) {
        const auto count = sqlite_count(row[Input + i]);
        if (!count) {
            ++tally.bad_count;
            return;
        }
        counts[i] = count->value_or(0);
    }
    UsageRecord record;
    record.source = Source::MiniMax;
    record.input_tokens = counts[0];
    record.output_tokens = counts[1];
    record.cache_read_tokens = counts[3];
    record.cache_creation_tokens = counts[4];
    if (counts[2] > counts[1] && !checked_add(record.output_tokens, counts[2])) {
        ++tally.bad_count;
        return;
    }
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens) || !checked_add(sum, record.output_tokens) ||
        !checked_add(sum, record.cache_read_tokens) || !checked_add(sum, record.cache_creation_tokens)) {
        ++tally.bad_count;
        return;
    }
    if (sum == 0) return;
    const auto id = sqlite_count(row[Id]);
    record.session_id = sqlite_text(row[Session]);
    if (!id || !*id || record.session_id.empty()) {
        ++tally.bad_identity;
        return;
    }
    set_model(record, sqlite_text(row[Model]));
    record.timestamp_ms = fallback_ms;
    if (const auto time = sqlite_count(row[Time]); time && *time && **time > 0) record.timestamp_ms = **time;
    record.project = last_folder(sqlite_text(row[Dir]));
    // The row id is only unique within one database, the session id across them.
    record.dedup_key = "minimax:" + record.session_id + ":" + std::to_string(**id);
    record.sequence = static_cast<std::int64_t>(result.records.size());
    result.records.push_back(std::move(record));
}

}  // namespace

ParseResult read_minimax_database(SqliteSource& db, const LogFile& file, std::string path) {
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
    if (!db.query(
            sql,
            [&](const std::vector<SqliteValue>& row) {
                add_row(row, file.mtime_unix_ms, result, tally);
                return true;
            },
            error)) {
        result.unread = true;
        result.warnings.push_back({path, "Could not read the database: " + error, WarningKind::Skipped});
        return result;
    }
    if (tally.bad_count > 0)
        result.warnings.push_back(
            {path, std::to_string(tally.bad_count) + " usage row(s) have an unsupported token count, skipped",
             WarningKind::Skipped});
    if (tally.bad_identity > 0)
        result.warnings.push_back({path,
                                   std::to_string(tally.bad_identity) + " usage row(s) have no id or session, skipped",
                                   WarningKind::Skipped});
    return result;
}

std::vector<UsageRecord> dedup_minimax(std::vector<UsageRecord> records) {
    std::unordered_set<std::string> seen;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source == Source::MiniMax && !record.dedup_key.empty() && !seen.insert(record.dedup_key).second)
            continue;
        kept.push_back(std::move(record));
    }
    return kept;
}

}  // namespace burndot
