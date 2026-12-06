// Amp keeps one JSON document per thread, <root>/threads/T-<id>.json, with the thread id and its messages.
// Current versions put each call's usage on the assistant message:
//   {"role":"assistant","messageId":10,"timestamp":"...Z","model":"gpt-5",
//    "usage":{"model":"gpt-5","inputTokens":10,"outputTokens":178,"cacheCreationInputTokens":986,
//             "cacheReadInputTokens":11372,"totalTokens":12546,"timestamp":"...Z"}}
// Older versions kept a usageLedger with one event per call ({"id","timestamp","model","tokens":{"input",
// "output","total"},"toMessageId"}) and the cache counts on the message the event points to. A thread with
// a ledger is read from the ledger only, since its messages describe the same calls. Input excludes the
// cache. A total above the parts is counted as unexplained tokens (in the total, not priced). Only these
// fields are read; the messages' text is never kept.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <unordered_map>

namespace burndot {
namespace {

std::optional<std::int64_t> billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens)) return std::nullopt;
    if (!checked_add(sum, record.output_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_creation_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_read_tokens)) return std::nullopt;
    return sum;
}

std::int64_t count_of(yyjson_val* object, const char* key) { return nonneg(jint_key(object, key)); }

// A message's usage also carries its credits, a fraction; only the counts must be whole.
bool usage_counts_ok(yyjson_val* usage) {
    return named_counts_ok(
        usage, {"inputTokens", "outputTokens", "cacheCreationInputTokens", "cacheReadInputTokens", "totalTokens"});
}

bool is_assistant(yyjson_val* message) {
    const char* role = jstr(message, "role");
    return role && std::string_view(role) == "assistant";
}

// A message id is a number in current threads; older ones may use text.
std::string id_text(yyjson_val* value) {
    if (const auto number = jint(value)) return std::to_string(*number);
    if (value && yyjson_is_str(value)) return yyjson_get_str(value);
    return {};
}

class AmpReader {
public:
    AmpReader(std::string thread, std::string path, std::int64_t fallback_ms)
        : thread_(std::move(thread)), path_(std::move(path)), fallback_ms_(fallback_ms) {}

    // One call. where names it in a warning; stamp and model may be null.
    void add(const std::string& where, std::int64_t input, std::int64_t output, std::int64_t cache_creation,
             std::int64_t cache_read, std::int64_t total, const char* model, const char* stamp, const std::string& id) {
        UsageRecord record;
        record.source = Source::Amp;
        record.session_id = thread_;
        record.input_tokens = input;
        record.output_tokens = output;
        record.cache_creation_tokens = cache_creation;
        record.cache_read_tokens = cache_read;
        const auto counted = billable(record);
        if (!counted) {
            result_.warnings.push_back({path_, where + "token total overflowed", WarningKind::Skipped});
            return;
        }
        if (total > *counted) record.unexplained_tokens = total - *counted;
        if (*counted == 0 && record.unexplained_tokens == 0) return;
        record.model = model && *model ? model : "unknown";
        record.timestamp_ms = fallback_ms_;
        std::int64_t parsed = 0;
        if (stamp && parse_timestamp_ms(stamp, parsed)) record.timestamp_ms = parsed;
        if (!id.empty()) record.dedup_key = "amp:" + thread_ + ":" + id;
        record.sequence = static_cast<std::int64_t>(result_.records.size());
        result_.records.push_back(std::move(record));
    }

    void warn(std::string message, WarningKind kind) { result_.warnings.push_back({path_, std::move(message), kind}); }
    ParseResult finish() { return std::move(result_); }

private:
    std::string thread_;
    std::string path_;
    std::int64_t fallback_ms_;
    ParseResult result_;
};

}  // namespace

ParseResult parse_amp_thread(std::string_view text, std::string fallback_thread, std::string path,
                             std::int64_t fallback_ms) {
    YyDoc doc = parse_json(text);
    yyjson_val* root = doc.root();
    if (!root || !yyjson_is_obj(root)) {
        ParseResult result;
        result.warnings.push_back({path, "The thread is not a JSON object", WarningKind::Skipped});
        result.unread = true;
        return result;
    }
    const char* id = jstr(root, "id");
    AmpReader reader(id && *id ? std::string(id) : std::move(fallback_thread), path, fallback_ms);
    yyjson_val* messages = jobj(root, "messages");
    if (messages && !yyjson_is_arr(messages)) messages = nullptr;

    yyjson_val* ledger = jobj(jobj(root, "usageLedger"), "events");
    if (ledger && yyjson_is_arr(ledger)) {
        // The ledger has no cache counts: they are on the assistant message each event points to.
        std::unordered_map<std::string, std::pair<std::int64_t, std::int64_t>> cache;
        std::size_t index = 0, max = 0;
        yyjson_val* message = nullptr;
        if (messages) {
            yyjson_arr_foreach(messages, index, max, message) {
                if (!yyjson_is_obj(message) || !is_assistant(message)) continue;
                const std::string key = id_text(jobj(message, "messageId"));
                yyjson_val* usage = jobj(message, "usage");
                if (key.empty() || !usage || !yyjson_is_obj(usage) || !usage_counts_ok(usage)) continue;
                cache[key] = {count_of(usage, "cacheCreationInputTokens"), count_of(usage, "cacheReadInputTokens")};
            }
        }
        yyjson_val* event = nullptr;
        yyjson_arr_foreach(ledger, index, max, event) {
            const std::string where = "Ledger event " + std::to_string(index + 1) + ": ";
            yyjson_val* tokens = jobj(event, "tokens");
            if (!yyjson_is_obj(event) || !tokens || !yyjson_is_obj(tokens)) continue;
            if (!object_counts_ok(tokens)) {
                reader.warn(where + "unsupported token count", WarningKind::Skipped);
                continue;
            }
            std::pair<std::int64_t, std::int64_t> cached{0, 0};
            if (const auto found = cache.find(id_text(jobj(event, "toMessageId"))); found != cache.end()) {
                cached = found->second;
            }
            const char* event_id = jstr(event, "id");
            reader.add(where, count_of(tokens, "input"), count_of(tokens, "output"), cached.first, cached.second,
                       count_of(tokens, "total"), jstr(event, "model"), jstr(event, "timestamp"),
                       event_id ? event_id : "");
        }
        return reader.finish();
    }

    if (messages) {
        std::size_t index = 0, max = 0;
        yyjson_val* message = nullptr;
        yyjson_arr_foreach(messages, index, max, message) {
            if (!yyjson_is_obj(message) || !is_assistant(message)) continue;
            yyjson_val* usage = jobj(message, "usage");
            if (!usage || !yyjson_is_obj(usage)) continue;
            const std::string where = "Message " + std::to_string(index + 1) + ": ";
            if (!usage_counts_ok(usage)) {
                reader.warn(where + "unsupported token count", WarningKind::Skipped);
                continue;
            }
            const char* model = jstr(usage, "model");
            if (!model || !*model) model = jstr(message, "model");
            const char* stamp = jstr(usage, "timestamp");
            if (!stamp || !*stamp) stamp = jstr(message, "timestamp");
            reader.add(where, count_of(usage, "inputTokens"), count_of(usage, "outputTokens"),
                       count_of(usage, "cacheCreationInputTokens"), count_of(usage, "cacheReadInputTokens"),
                       count_of(usage, "totalTokens"), model, stamp, id_text(jobj(message, "messageId")));
        }
    }
    return reader.finish();
}

// The same thread can be under two configured roots. Each call counts once, the copy with more tokens.
std::vector<UsageRecord> dedup_amp(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Amp || record.dedup_key.empty()) {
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
        if (billable(record).value_or(0) > billable(prior).value_or(0)) prior = std::move(record);
    }
    return kept;
}

}  // namespace burndot
