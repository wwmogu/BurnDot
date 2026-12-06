// ZCode keeps a usage ledger in <ZCODE_HOME or ~/.zcode>/cli/db/db.sqlite: one model_usage row per model
// request (id, session_id, started_at in ms, model_id, provider_id, status, input_tokens, output_tokens,
// cache_read_input_tokens, cache_creation_input_tokens, computed_total_tokens), and a session table with each
// session's working directory. Only completed rows are counted. input_tokens includes both cache slices, so
// they are taken out of input (each bounded by what input leaves). A computed total above the parts is
// counted as unexplained tokens. A row without a model or start time is counted as "unknown" at the
// database's time. ZCode records no cost, so the price table is used. Only those columns and the
// session's directory are read, never prompts, content or raw usage.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/sqlite_value.hpp"

#include "json_util.hpp"
#include "sqlite_fields.hpp"

#include <algorithm>
#include <unordered_set>

namespace burndot {
namespace {

enum Column { Id, Session, Started, Model, Provider, Input, Output, CacheRead, CacheWrite, Total, Dir };
constexpr int kColumns = Dir + 1;

bool has(const std::vector<std::string>& columns, std::string_view name) {
    return std::find(columns.begin(), columns.end(), name) != columns.end();
}

// The query for the columns this database has. Empty when a required column is missing.
std::string query_for(SqliteSource& db, std::string& missing, std::string& error) {
    const std::vector<std::string> usage = db.columns("model_usage", error);
    for (const char* name : {"id", "session_id", "started_at", "model_id", "status", "input_tokens", "output_tokens"}) {
        if (!has(usage, name)) {
            missing = usage.empty() ? "model_usage table" : std::string("model_usage.") + name;
            return {};
        }
    }
    const auto optional = [&](const char* name) {
        return has(usage, name) ? std::string("m.\"") + name + "\"" : std::string("NULL");
    };
    const std::vector<std::string> sessions = db.columns("session", error);
    const bool joined = has(sessions, "id") && has(sessions, "directory");
    std::string sql = "SELECT m.id, m.session_id, m.started_at, m.model_id, " + optional("provider_id") +
                      ", m.input_tokens, m.output_tokens, " + optional("cache_read_input_tokens") + ", " +
                      optional("cache_creation_input_tokens") + ", " + optional("computed_total_tokens") + ", " +
                      (joined ? "s.directory" : "NULL") + " FROM model_usage AS m";
    if (joined) sql += " LEFT JOIN session AS s ON s.id = m.session_id";
    return sql + " WHERE m.status = 'completed'";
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
    const std::int64_t input = counts[0];
    UsageRecord record;
    record.source = Source::ZCode;
    record.output_tokens = counts[1];
    record.cache_read_tokens = std::min(counts[2], input);
    record.cache_creation_tokens = std::min(counts[3], input - record.cache_read_tokens);
    record.input_tokens = input - record.cache_read_tokens - record.cache_creation_tokens;
    std::int64_t sum = 0;
    if (!checked_add(sum, input) || !checked_add(sum, record.output_tokens)) {
        ++tally.bad_count;
        return;
    }
    if (counts[4] > sum) record.unexplained_tokens = counts[4] - sum;
    if (sum == 0 && record.unexplained_tokens == 0) return;
    const std::string id = sqlite_text(row[Id]);
    record.session_id = sqlite_text(row[Session]);
    if (id.empty() || record.session_id.empty()) {
        ++tally.bad_identity;
        return;
    }
    // A row without a model or a start time is still counted: as "unknown", at the database's time.
    record.model = sqlite_text(row[Model]);
    if (record.model.empty()) record.model = "unknown";
    record.timestamp_ms = fallback_ms;
    if (const auto started = sqlite_count(row[Started]); started && *started && **started > 0)
        record.timestamp_ms = **started;
    record.route_provider = sqlite_text(row[Provider]);
    record.project = last_folder(sqlite_text(row[Dir]));
    record.dedup_key = "zcode:" + id;
    record.sequence = static_cast<std::int64_t>(result.records.size());
    result.records.push_back(std::move(record));
}

}  // namespace

ParseResult read_zcode_database(SqliteSource& db, const LogFile& file, std::string path) {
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

std::vector<UsageRecord> dedup_zcode(std::vector<UsageRecord> records) {
    std::unordered_set<std::string> seen;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source == Source::ZCode && !record.dedup_key.empty() && !seen.insert(record.dedup_key).second)
            continue;
        kept.push_back(std::move(record));
    }
    return kept;
}

}  // namespace burndot
