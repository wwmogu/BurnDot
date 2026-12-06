// Forge (antinomyhq/forge) keeps its conversations in <base>/.forge.db, table conversations (conversation_id,
// title, workspace_id, context, created_at, updated_at, metrics). context is the conversation as JSON; each entry
// of its messages array may carry the usage of the request that produced it:
//   {"message":{"text":{"role":"Assistant","content":"...","model":"claude-sonnet-4-5"}},
//    "usage":{"prompt_tokens":{"actual":5000},"completion_tokens":{"actual":300},"total_tokens":{"actual":5300},
//             "cached_tokens":{"actual":4000},"cost":0.012}}
// A count is {"actual": n} or, when Forge only estimated it, {"approx": n}; estimates are not counted. The prompt
// count includes the cache: reads are in cached_tokens, writes are not reported apart and stay in input. cost is
// set when the provider reported one. SQLite picks the usage and the model out of each message inside the query,
// so message text never reaches BurnDot. The times are UTC without a zone, "YYYY-MM-DD HH:MM:SS.ffffff"; Forge
// keeps none per message, so every message of a conversation is dated when the conversation was last updated, and
// load_usage keeps the date of a message an earlier scan saw (ScanDating::AtRowTime, date_by_scans).
// A compacted conversation drops the usage of the messages it replaced. The database is opened read-only.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"
#include "burndot/sqlite_value.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"
#include "sqlite_fields.hpp"

#include <algorithm>
#include <unordered_set>

namespace burndot {
namespace {

enum Column { Conversation, Updated, Created, Index, Usage, Model };
constexpr int kColumns = Model + 1;

bool has(const std::vector<std::string>& columns, std::string_view name) {
    return std::find(columns.begin(), columns.end(), name) != columns.end();
}

// A malformed context would make json_each fail the whole query, so it reads as an empty object instead.
constexpr const char* kQuery =
    "SELECT c.conversation_id, c.updated_at, c.created_at, m.key, json_extract(m.value, '$.usage'), "
    "json_extract(m.value, '$.message.text.model') FROM conversations AS c, "
    "json_each(CASE WHEN json_valid(c.context) THEN c.context ELSE '{}' END, '$.messages') AS m "
    "WHERE json_type(m.value, '$.usage') = 'object'";

struct Tally {
    int bad_count = 0;
    int estimated = 0;
};

enum class Count { Absent, Actual, Approx, Bad };

// {"actual": n} or {"approx": n}; Forge's older files wrote the variant names capitalized.
Count read_count(yyjson_val* usage, const char* key, std::int64_t& out) {
    yyjson_val* value = jobj(usage, key);
    out = 0;
    if (!value || yyjson_is_null(value)) return Count::Absent;
    if (!yyjson_is_obj(value)) return Count::Bad;
    for (const char* name : {"actual", "Actual"}) {
        if (yyjson_val* number = jobj(value, name)) {
            const auto count = jint(number);
            if (!count) return Count::Bad;
            out = std::max<std::int64_t>(*count, 0);
            return Count::Actual;
        }
    }
    for (const char* name : {"approx", "Approx"})
        if (jobj(value, name)) return Count::Approx;
    return Count::Bad;
}

// "2026-12-01 10:00:00.123456" in UTC, as Diesel stores a timestamp without a zone.
bool parse_naive_utc(const std::string& text, std::int64_t& ms) {
    if (text.empty()) return false;
    return parse_timestamp_ms(text, ms) || parse_timestamp_ms(text + "Z", ms);
}

void add_row(const std::vector<SqliteValue>& row, std::int64_t fallback_ms, ParseResult& result, Tally& tally) {
    if (row.size() != kColumns) return;
    const std::string conversation = sqlite_text(row[Conversation]);
    if (conversation.empty() || row[Usage].type != SqliteValue::Type::Text) return;
    YyDoc doc = parse_json(row[Usage].text);
    yyjson_val* usage = doc.root();
    if (!usage || !yyjson_is_obj(usage)) return;
    std::int64_t prompt = 0;
    std::int64_t completion = 0;
    std::int64_t cached = 0;
    std::int64_t total = 0;
    const Count counts[] = {read_count(usage, "prompt_tokens", prompt),
                            read_count(usage, "completion_tokens", completion),
                            read_count(usage, "cached_tokens", cached), read_count(usage, "total_tokens", total)};
    if (std::find(std::begin(counts), std::end(counts), Count::Bad) != std::end(counts)) {
        ++tally.bad_count;
        return;
    }
    // An estimate of the prompt or the reply: Forge did not get the provider's numbers, so nothing is counted.
    if (counts[0] == Count::Approx || counts[1] == Count::Approx) {
        ++tally.estimated;
        return;
    }
    if (counts[2] == Count::Approx) cached = 0;
    UsageRecord record;
    record.source = Source::Forge;
    record.cache_read_tokens = std::min(cached, prompt);
    record.input_tokens = prompt - record.cache_read_tokens;
    record.output_tokens = completion;
    std::int64_t sum = 0;
    if (!checked_add(sum, prompt) || !checked_add(sum, completion)) {
        ++tally.bad_count;
        return;
    }
    // Only a total: counted, not priced.
    if (sum == 0 && counts[3] == Count::Actual) record.unexplained_tokens = total;
    if (sum == 0 && record.unexplained_tokens == 0) return;
    if (const auto cost = jreal_key(usage, "cost"); cost && *cost >= 0) record.stored_cost_usd = *cost;
    record.session_id = conversation;
    record.model = sqlite_text(row[Model]);
    if (record.model.empty()) record.model = "unknown";
    record.timestamp_ms = fallback_ms;
    std::int64_t parsed = 0;
    if (parse_naive_utc(sqlite_text(row[Updated]), parsed) || parse_naive_utc(sqlite_text(row[Created]), parsed))
        record.timestamp_ms = parsed;
    const auto index = sqlite_count(row[Index]);
    record.dedup_key = "forge:" + conversation + ":" + (index && *index ? std::to_string(**index) : "?");
    record.sequence = static_cast<std::int64_t>(result.records.size());
    result.records.push_back(std::move(record));
}

}  // namespace

ParseResult read_forge_database(SqliteSource& db, const LogFile& file, std::string path) {
    ParseResult result;
    std::string error;
    const std::vector<std::string> columns = db.columns("conversations", error);
    for (const char* name : {"conversation_id", "context", "created_at", "updated_at"}) {
        if (!has(columns, name)) {
            result.unread = true;
            result.warnings.push_back(
                {path,
                 "The database has no " +
                     (columns.empty() ? std::string("conversations table") : std::string("conversations.") + name),
                 WarningKind::Skipped});
            return result;
        }
    }
    Tally tally;
    if (!db.query(
            kQuery,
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
            {path, std::to_string(tally.bad_count) + " message(s) have an unsupported token count, skipped",
             WarningKind::Skipped});
    if (tally.estimated > 0)
        result.warnings.push_back(
            {path, std::to_string(tally.estimated) + " message(s) have only Forge's own token estimate, not counted",
             WarningKind::Info});
    // The file each row came from tells copies of one database apart (keep_one_copy).
    for (auto& record : result.records) record.source_path = path;
    return result;
}

// The same database can be reached from two roots (FORGE_CONFIG and a default, or ~/forge and ~/.forge holding
// copies). A message counts once by conversation and position; it can be several rows (date_by_scans), so the
// rows of the copy seen first are kept.
std::vector<UsageRecord> dedup_forge(std::vector<UsageRecord> records) {
    return keep_one_copy(std::move(records), Source::Forge,
                         [](const CopyTotals&, const CopyTotals&) { return false; });
}

}  // namespace burndot
