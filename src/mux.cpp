// Mux (coder/mux, renamed Xum) keeps each workspace in <root>/sessions/<workspace>/: chat.jsonl holds the
// current history, chat-archive.jsonl the older rows rotated out of it, and headless-usage.jsonl the calls that
// leave no chat row (titles, status lines, memory). A finished sub-agent's files are copied to
// subagent-transcripts/<task>/ under its parent. A chat row is one message; an assistant reply carries
//   {"id":"...","role":"assistant","metadata":{"timestamp":1765000000000,"model":"anthropic:claude-sonnet-4-5",
//    "usage":{"inputTokens":1200,"outputTokens":300,"reasoningTokens":100,"cachedInputTokens":800},
//    "providerMetadata":{"anthropic":{"cacheCreationInputTokens":200}},
//    "toolModelUsages":[{"model":"openai:gpt-5-mini","usage":{...}}]}}
// and a headless line is {"timestamp":...,"model":"...","usage":{...},"providerMetadata":{...}}. Usage follows
// the AI SDK: input includes the cache reads and writes, output includes the reasoning. A tool that called a
// model of its own (toolModelUsages) is one more call. Only these fields are read; the message parts (prompts,
// replies, tool calls) are never kept.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <unordered_set>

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

bool usage_counts_ok(yyjson_val* usage) {
    if (!named_counts_ok(usage, {"inputTokens", "outputTokens", "totalTokens", "reasoningTokens", "cachedInputTokens"}))
        return false;
    yyjson_val* in = jobj(usage, "inputTokenDetails");
    yyjson_val* out = jobj(usage, "outputTokenDetails");
    return (!in || !yyjson_is_obj(in) || named_counts_ok(in, {"cacheReadTokens", "cacheWriteTokens"})) &&
           (!out || !yyjson_is_obj(out) || named_counts_ok(out, {"reasoningTokens"}));
}

std::optional<std::int64_t> nested(yyjson_val* usage, const char* group, const char* key) {
    yyjson_val* object = jobj(usage, group);
    return object && yyjson_is_obj(object) ? jint_key(object, key) : std::nullopt;
}

// "anthropic:claude-sonnet-4-5" is priced as claude-sonnet-4-5; the provider is kept as the route.
void set_model(UsageRecord& record, const char* model) {
    std::string name = model ? model : "";
    const auto colon = name.find(':');
    if (colon != std::string::npos && colon > 0 && colon + 1 < name.size()) {
        record.route_provider = name.substr(0, colon);
        name = name.substr(colon + 1);
    }
    record.model = name.empty() ? "unknown" : name;
}

// Mux moved to the AI SDK 6 on 2026-02-05 (its commit 6b9dce9). Before that, Anthropic reported input without
// the cache counts; every other provider, and every row since, includes them.
constexpr std::int64_t kSdk6Ms = 1770323427000;

// True for a row whose input does not include the cache: an Anthropic row in the flat shape, written before the
// AI SDK 6. The nested token details only exist since the SDK 6. A row with no time is read as current.
bool cache_outside_input(yyjson_val* usage, const char* model, std::optional<std::int64_t> stamp) {
    if (jobj(usage, "inputTokenDetails") || jobj(usage, "outputTokenDetails")) return false;
    if (!stamp || *stamp <= 0 || *stamp >= kSdk6Ms) return false;
    return model && std::string_view(model).starts_with("anthropic:");
}

struct Call {
    yyjson_val* usage = nullptr;
    yyjson_val* provider_metadata = nullptr;
    const char* model = nullptr;
    std::string id;  // empty: dedup by fingerprint only
};

class MuxReader {
public:
    MuxReader(std::string session_id, std::string path, std::int64_t fallback_ms)
        : session_(std::move(session_id)), path_(std::move(path)), fallback_ms_(fallback_ms) {}

    void add(const std::string& where, const Call& call, std::optional<std::int64_t> stamp) {
        yyjson_val* usage = call.usage;
        if (!usage || !yyjson_is_obj(usage)) return;
        if (!usage_counts_ok(usage)) {
            result_.warnings.push_back({path_, where + "unsupported token count", WarningKind::Skipped});
            return;
        }
        const std::int64_t input = nonneg(jint_key(usage, "inputTokens"));
        const std::int64_t output = nonneg(jint_key(usage, "outputTokens"));
        const std::int64_t total = nonneg(jint_key(usage, "totalTokens"));
        auto cached_field = jint_key(usage, "cachedInputTokens");
        if (!cached_field) cached_field = nested(usage, "inputTokenDetails", "cacheReadTokens");
        std::optional<std::int64_t> write_field;
        yyjson_val* anthropic = call.provider_metadata ? jobj(call.provider_metadata, "anthropic") : nullptr;
        if (anthropic && yyjson_is_obj(anthropic)) write_field = jint_key(anthropic, "cacheCreationInputTokens");
        if (!write_field) write_field = nested(usage, "inputTokenDetails", "cacheWriteTokens");
        auto reasoning_field = jint_key(usage, "reasoningTokens");
        if (!reasoning_field) reasoning_field = nested(usage, "outputTokenDetails", "reasoningTokens");

        UsageRecord record;
        record.source = Source::Mux;
        record.session_id = session_;
        // Input includes both cache counts, except in an Anthropic row written before Mux moved to the AI SDK 6.
        // A row whose input is below its cache counts can only be such a row too, so input stays as written.
        record.cache_read_tokens = nonneg(cached_field);
        record.cache_creation_tokens = nonneg(write_field);
        std::int64_t cache = 0;
        if (!checked_add(cache, record.cache_read_tokens) || !checked_add(cache, record.cache_creation_tokens)) {
            result_.warnings.push_back({path_, where + "token total overflowed", WarningKind::Skipped});
            return;
        }
        record.input_tokens = cache_outside_input(usage, call.model, stamp) || input < cache ? input : input - cache;
        // Output includes the reasoning, which is billed as output: it stays inside the count.
        record.output_tokens = output;
        record.reasoning_tokens = std::min(nonneg(reasoning_field), output);
        const auto counted = billable(record);
        if (!counted) {
            result_.warnings.push_back({path_, where + "token total overflowed", WarningKind::Skipped});
            return;
        }
        // Only a total: counted, but which part was the reply is unknown, so it is not priced.
        if (*counted == 0 && input == 0 && output == 0) record.unexplained_tokens = total;
        if (*counted == 0 && record.unexplained_tokens == 0) return;
        set_model(record, call.model);
        record.timestamp_ms = stamp && *stamp > 0 ? *stamp : fallback_ms_;
        // A fork or a sub-agent's archive copies rows to another folder. A copy keeps the message id, and also
        // its time, model and counts, which make the fingerprint.
        if (!call.id.empty()) record.dedup_key = "mux:" + call.id;
        record.fingerprint =
            record.model + '\x1f' + record.route_provider + '\x1f' + std::to_string(record.timestamp_ms) + '\x1f' +
            std::to_string(record.input_tokens) + '\x1f' + std::to_string(record.output_tokens) + '\x1f' +
            std::to_string(record.cache_read_tokens) + '\x1f' + std::to_string(record.cache_creation_tokens) + '\x1f' +
            std::to_string(record.unexplained_tokens);
        record.sequence = static_cast<std::int64_t>(result_.records.size());
        result_.records.push_back(std::move(record));
    }

    ParseResult& result() { return result_; }

private:
    std::string session_;
    std::string path_;
    std::int64_t fallback_ms_;
    ParseResult result_;
};

}  // namespace

ParseResult parse_mux_jsonl(std::string_view text, std::string session_id, std::string path, std::int64_t fallback_ms) {
    MuxReader reader(std::move(session_id), path, fallback_ms);
    ParseResult& result = reader.result();
    const bool closed = text.empty() || text.back() == '\n' || text.back() == '\r';
    int last_line = 0;
    for_each_line(text, [&](int, std::string_view) { ++last_line; });
    for_each_line(text, [&](int line, std::string_view row) {
        // Most rows are prompts and replies without usage.
        if (row.find("\"usage\"") == std::string_view::npos) return;
        const std::string where = "Line " + std::to_string(line) + ": ";
        YyDoc doc = parse_json(row);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) {
            const bool torn = !closed && line == last_line;
            result.warnings.push_back({path,
                                       where + (torn ? "Torn last line was skipped" : "Line is not a JSON object"),
                                       torn ? WarningKind::Skipped : WarningKind::Info});
            return;
        }
        yyjson_val* metadata = jobj(root, "metadata");
        if (!metadata || !yyjson_is_obj(metadata)) {
            // A headless-usage.jsonl line: the call itself, no message around it.
            if (!jobj(root, "role")) {
                Call call{jobj(root, "usage"), jobj(root, "providerMetadata"), jstr(root, "model"), {}};
                reader.add(where, call, jint_key(root, "timestamp"));
            }
            return;
        }
        const char* role = jstr(root, "role");
        if (!role || std::string_view(role) != "assistant") return;
        const char* id = jstr(root, "id");
        const std::string message_id = id && *id ? id : "";
        const auto stamp = jint_key(metadata, "timestamp");
        Call own{jobj(metadata, "usage"), jobj(metadata, "providerMetadata"), jstr(metadata, "model"), message_id};
        reader.add(where, own, stamp);
        yyjson_val* tools = jobj(metadata, "toolModelUsages");
        if (!tools || !yyjson_is_arr(tools)) return;
        std::size_t index = 0;
        std::size_t max = 0;
        yyjson_val* tool = nullptr;
        yyjson_arr_foreach(tools, index, max, tool) {
            if (!yyjson_is_obj(tool)) continue;
            const char* model = jstr(tool, "model");
            if (!model || !*model) continue;
            Call call{jobj(tool, "usage"), jobj(tool, "providerMetadata"), model,
                      message_id.empty() ? std::string() : message_id + "#tool" + std::to_string(index)};
            const auto tool_stamp = jint_key(tool, "timestamp");
            reader.add(where, call, tool_stamp ? tool_stamp : stamp);
        }
    });
    return std::move(result);
}

// The same call can be in a workspace and in its fork, in chat.jsonl and chat-archive.jsonl while Mux rotates
// them, or in a sub-agent's folder and its archived copy. Each counts once: by message id, and by the
// fingerprint for a copy that got a new id.
std::vector<UsageRecord> dedup_mux(std::vector<UsageRecord> records) {
    std::unordered_set<std::string> ids;
    std::unordered_set<std::string> fingerprints;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Mux) {
            kept.push_back(std::move(record));
            continue;
        }
        const bool seen_id = !record.dedup_key.empty() && ids.contains(record.dedup_key);
        const bool seen_print = !record.fingerprint.empty() && fingerprints.contains(record.fingerprint);
        if (!record.dedup_key.empty()) ids.insert(record.dedup_key);
        if (!record.fingerprint.empty()) fingerprints.insert(record.fingerprint);
        if (seen_id || seen_print) continue;
        kept.push_back(std::move(record));
    }
    return kept;
}

}  // namespace burndot
