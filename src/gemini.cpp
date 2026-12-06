// Gemini CLI saves each chat under ~/.gemini/tmp/<project>/chats/ (a sub-agent's chat one folder deeper).
// Current versions append JSONL: a metadata line with the sessionId, then one line per message, plus
// "$set", "$patch" and "$rewindTo" records. A message is written again when its token counts arrive, so
// the last line for a message id wins. Older versions wrote one JSON document {sessionId, messages: [...]};
// resuming such a chat starts a .jsonl copy next to it, so the same message id can be in both files.
// Only model replies (type "gemini") carry usage:
//   {"id":"m2","timestamp":"...Z","type":"gemini","model":"gemini-2.5-pro",
//    "tokens":{"input":1200,"output":80,"cached":1000,"thoughts":40,"tool":5,"total":1325}}
// input is the prompt including the cached part; thoughts and tool are counted on their own. A rewind
// hides messages from the chat, but their tokens were spent, so rewound messages still count.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <unordered_map>

namespace burndot {
namespace {

std::int64_t count_of(yyjson_val* tokens, const char* key) { return nonneg(jint_key(tokens, key)); }

std::optional<std::int64_t> billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens)) return std::nullopt;
    if (!checked_add(sum, record.output_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_read_tokens)) return std::nullopt;
    return sum;
}

class GeminiReader {
public:
    GeminiReader(std::string project, std::string path, std::int64_t fallback_ms)
        : project_(std::move(project)), path_(std::move(path)), fallback_ms_(fallback_ms) {}

    void session(yyjson_val* object) {
        if (const char* id = jstr(object, "sessionId"); id && *id) session_id_ = id;
    }

    // One message object. line is 0 for a message inside a JSON document.
    void message(yyjson_val* message, int line) {
        const char* type = jstr(message, "type");
        if (!type || std::string_view(type) != "gemini") return;
        yyjson_val* tokens = jobj(message, "tokens");
        if (!tokens || !yyjson_is_obj(tokens)) return;
        const std::string where = line > 0 ? "Line " + std::to_string(line) + ": " : std::string();
        if (!object_counts_ok(tokens)) {
            result_.warnings.push_back({path_, where + "unsupported token count", WarningKind::Skipped});
            return;
        }
        const std::int64_t prompt = count_of(tokens, "input");
        const std::int64_t cached = count_of(tokens, "cached");
        const std::int64_t thoughts = count_of(tokens, "thoughts");
        const std::int64_t tool = count_of(tokens, "tool");
        std::int64_t output = count_of(tokens, "output");

        UsageRecord record;
        record.source = Source::Gemini;
        record.project = project_;
        record.session_id = session_id_;
        const char* model = jstr(message, "model");
        record.model = model && *model ? model : "unknown";
        // The prompt count includes the cached part, unless the logged total says the cache was counted
        // on top of it.
        std::int64_t sum = 0;
        const auto total = jint_key(tokens, "total");
        const bool cache_on_top = cached > 0 && total && checked_add(sum, prompt) && checked_add(sum, output) &&
                                  checked_add(sum, thoughts) && checked_add(sum, tool) && checked_add(sum, cached) &&
                                  *total == sum;
        record.cache_read_tokens = cache_on_top ? cached : std::min(cached, prompt);
        record.input_tokens = cache_on_top ? prompt : prompt - record.cache_read_tokens;
        if (!checked_add(record.input_tokens, tool) || !checked_add(output, thoughts)) {
            result_.warnings.push_back({path_, where + "token total overflowed", WarningKind::Skipped});
            return;
        }
        record.output_tokens = output;
        record.reasoning_tokens = thoughts;
        record.timestamp_ms = fallback_ms_;
        if (const char* stamp = jstr(message, "timestamp")) {
            std::int64_t parsed = 0;
            if (parse_timestamp_ms(stamp, parsed)) record.timestamp_ms = parsed;
        }
        const auto counted = billable(record);
        if (!counted) {
            result_.warnings.push_back({path_, where + "token total overflowed", WarningKind::Skipped});
            return;
        }
        if (*counted == 0) return;

        const char* id = jstr(message, "id");
        const std::string key = id && *id ? std::string(id) : "line" + std::to_string(line) + "#" +
                                                                   std::to_string(result_.records.size());
        record.sequence = static_cast<std::int64_t>(by_id_.size());
        if (id && *id && !session_id_.empty()) record.dedup_key = session_id_ + ":" + id;
        auto found = by_id_.find(key);
        if (found != by_id_.end()) {
            record.sequence = result_.records[found->second].sequence;
            result_.records[found->second] = std::move(record);
            return;
        }
        by_id_.emplace(key, result_.records.size());
        result_.records.push_back(std::move(record));
    }

    void warn(std::string message, WarningKind kind) { result_.warnings.push_back({path_, std::move(message), kind}); }

    ParseResult finish() {
        // The session id can arrive after a message (a "$set" record), so stamp every row at the end.
        for (auto& record : result_.records) {
            if (record.session_id.empty() && !session_id_.empty()) {
                record.session_id = session_id_;
            }
        }
        return std::move(result_);
    }

private:
    std::string project_;
    std::string path_;
    std::int64_t fallback_ms_;
    std::string session_id_;
    ParseResult result_;
    std::unordered_map<std::string, std::size_t> by_id_;
};

}  // namespace

ParseResult parse_gemini_chat(std::string_view text, std::string project, std::string path, std::int64_t fallback_ms) {
    GeminiReader reader(std::move(project), path, fallback_ms);

    // An older chat file is one JSON document with a messages array.
    {
        YyDoc whole = parse_json(text);
        yyjson_val* root = whole.root();
        yyjson_val* messages = jobj(root, "messages");
        if (root && yyjson_is_obj(root) && messages && yyjson_is_arr(messages)) {
            reader.session(root);
            std::size_t index = 0, max = 0;
            yyjson_val* message = nullptr;
            yyjson_arr_foreach(messages, index, max, message) {
                if (yyjson_is_obj(message)) reader.message(message, 0);
            }
            return reader.finish();
        }
    }

    const bool closed = text.empty() || text.back() == '\n' || text.back() == '\r';
    int last_line = 0;
    for_each_line(text, [&](int, std::string_view) { ++last_line; });
    for_each_line(text, [&](int line, std::string_view row) {
        YyDoc doc = parse_json(row);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) {
            const bool torn = !closed && line == last_line;
            reader.warn("Line " + std::to_string(line) + ": " +
                            (torn ? "Torn last line was skipped" : "Line is not a JSON object"),
                        torn ? WarningKind::Skipped : WarningKind::Info);
            return;
        }
        if (yyjson_val* set = jobj(root, "$set"); set && yyjson_is_obj(set)) {
            reader.session(set);
            return;
        }
        if (jobj(root, "$patch") || jobj(root, "$rewindTo")) return;
        reader.session(root);
        reader.message(root, line);
    });
    return reader.finish();
}

// The same message can be in an older .json chat and in the .jsonl copy that resuming it started. Each
// message is counted once: the copy with more tokens wins, so a copy saved before its counts arrived does
// not undercount.
std::vector<UsageRecord> dedup_gemini(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Gemini || record.dedup_key.empty()) {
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
