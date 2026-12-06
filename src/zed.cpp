// Zed's agent keeps one row per thread in threads/threads.db under Zed's data folder: table threads (id,
// updated_at as RFC 3339 text, data_type, data, and in newer versions parent_id and folder_paths). data is the
// thread as JSON, zstd-compressed (data_type "zstd") or plain ("json"). Its cumulative_token_usage holds the
// thread's own running totals,
//   {"input_tokens":1200,"output_tokens":300,"cache_creation_input_tokens":200,"cache_read_input_tokens":4000}
// with zero counts left out, and model names the thread's model, {"provider":"anthropic","model":"..."}. Input
// excludes both cache counts, for every provider. A sub-agent is a thread of its own with its own totals.
// Zed keeps no time per request, so a thread's whole usage is dated when it was last updated. The data has to be
// decompressed and parsed whole, but only those two fields are read; messages are never kept. The database is
// opened read-only.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/sqlite_value.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"
#include "sqlite_fields.hpp"

#include <algorithm>
#include <unordered_map>

namespace burndot {
namespace {

enum Column { Id, Updated, DataType, Data, Folders };
constexpr int kColumns = Folders + 1;

bool has(const std::vector<std::string>& columns, std::string_view name) {
    return std::find(columns.begin(), columns.end(), name) != columns.end();
}

std::optional<std::int64_t> billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens)) return std::nullopt;
    if (!checked_add(sum, record.output_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_creation_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_read_tokens)) return std::nullopt;
    return sum;
}

struct Tally {
    int bad_count = 0;
    int bad_data = 0;
};

// The first of the thread's folders (one per line), as the project's last folder name.
std::string project_of(const std::string& folders) {
    const std::string first = folders.substr(0, folders.find('\n'));
    return last_folder(first);
}

void add_row(const std::vector<SqliteValue>& row, std::int64_t fallback_ms, ParseResult& result, Tally& tally) {
    if (row.size() != kColumns) return;
    const std::string id = sqlite_text(row[Id]);
    const std::string type = sqlite_text(row[DataType]);
    if (id.empty() || row[Data].type != SqliteValue::Type::Text) {
        ++tally.bad_data;
        return;
    }
    std::string text;
    if (type == "zstd") {
        ZstdResult plain = decompress_zstd(row[Data].text);
        if (!plain.ok || plain.dropped_bytes > 0) {
            ++tally.bad_data;
            return;
        }
        text = std::move(plain.text);
    } else if (type == "json") {
        text = row[Data].text;
    } else {
        ++tally.bad_data;
        return;
    }
    YyDoc doc = parse_json(text);
    yyjson_val* root = doc.root();
    if (!root || !yyjson_is_obj(root)) {
        ++tally.bad_data;
        return;
    }
    yyjson_val* usage = jobj(root, "cumulative_token_usage");
    if (!usage || !yyjson_is_obj(usage)) return;
    if (!named_counts_ok(usage,
                         {"input_tokens", "output_tokens", "cache_creation_input_tokens", "cache_read_input_tokens"})) {
        ++tally.bad_count;
        return;
    }
    UsageRecord record;
    record.source = Source::Zed;
    record.input_tokens = nonneg(jint_key(usage, "input_tokens"));
    record.output_tokens = nonneg(jint_key(usage, "output_tokens"));
    record.cache_creation_tokens = nonneg(jint_key(usage, "cache_creation_input_tokens"));
    record.cache_read_tokens = nonneg(jint_key(usage, "cache_read_input_tokens"));
    const auto counted = billable(record);
    if (!counted) {
        ++tally.bad_count;
        return;
    }
    if (*counted == 0) return;
    record.session_id = id;
    yyjson_val* model = jobj(root, "model");
    const char* name = model && yyjson_is_obj(model) ? jstr(model, "model") : nullptr;
    const char* provider = model && yyjson_is_obj(model) ? jstr(model, "provider") : nullptr;
    record.model = name && *name ? name : "unknown";
    if (provider) record.route_provider = provider;
    record.timestamp_ms = fallback_ms;
    std::int64_t parsed = 0;
    if (parse_timestamp_ms(sqlite_text(row[Updated]), parsed)) record.timestamp_ms = parsed;
    record.project = project_of(sqlite_text(row[Folders]));
    record.dedup_key = "zed:" + id;
    record.sequence = static_cast<std::int64_t>(result.records.size());
    result.records.push_back(std::move(record));
}

}  // namespace

ParseResult read_zed_database(SqliteSource& db, const LogFile& file, std::string path) {
    ParseResult result;
    std::string error;
    const std::vector<std::string> columns = db.columns("threads", error);
    for (const char* name : {"id", "updated_at", "data_type", "data"}) {
        if (!has(columns, name)) {
            result.unread = true;
            result.warnings.push_back({path,
                                       "The database has no " + (columns.empty() ? std::string("threads table")
                                                                                 : std::string("threads.") + name),
                                       WarningKind::Skipped});
            return result;
        }
    }
    const std::string sql = std::string("SELECT id, updated_at, data_type, data, ") +
                            (has(columns, "folder_paths") ? "folder_paths" : "NULL") + " FROM threads";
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
            {path, std::to_string(tally.bad_count) + " thread(s) have an unsupported token count, skipped",
             WarningKind::Skipped});
    if (tally.bad_data > 0)
        result.warnings.push_back(
            {path, std::to_string(tally.bad_data) + " thread(s) could not be decoded, skipped", WarningKind::Skipped});
    return result;
}

// A thread is one row, but the same database can be reached from two roots (a data folder given twice, or
// through the variable and the default). The copy updated last wins, then the one with more tokens.
std::vector<UsageRecord> dedup_zed(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Zed || record.dedup_key.empty()) {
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
        if (record.timestamp_ms > prior.timestamp_ms ||
            (record.timestamp_ms == prior.timestamp_ms && billable(record).value_or(0) > billable(prior).value_or(0)))
            prior = std::move(record);
    }
    return kept;
}

}  // namespace burndot
