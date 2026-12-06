// Cline and Roo Code (a Cline fork) keep one folder per task. Two layouts are read:
//
// The editor extension (and older Cline CLI versions) write tasks/<id>/ui_messages.json, a JSON array of the
// task's UI events. Each model request is a "say":"api_req_started" event whose text is itself JSON, filled
// in when the request finishes:
//   {"ts":1795654800000,"type":"say","say":"api_req_started","modelInfo":{"modelId":"claude-sonnet-4-5"},
//    "text":"{\"tokensIn\":100,\"tokensOut\":25,\"cacheWrites\":20,\"cacheReads\":10,\"cost\":0.002}"}
// Whether tokensIn includes the cache depends on the provider: Anthropic's API (and Claude on Bedrock or
// Vertex) reports input without it; OpenAI-style APIs (OpenAI, OpenRouter, DeepSeek, Gemini, Cline's own
// service, ...) report the prompt with its cached part inside, which is split out here. The provider is
// modelInfo.providerId, or Roo Code's "apiProtocol" in the text. An event with neither (older versions) is
// read as Anthropic-style, as ccusage and CodeBurn do, so its cache can be counted twice when the
// provider was OpenAI-style. Rollups (deleted_api_reqs, subagent_usage) repeat requests counted elsewhere or that
// were removed, and are not read.
//
// The Cline CLI writes sessions/<id>/<id>.messages.json, {"messages":[...]} where an assistant message has
//   "metrics":{"inputTokens":130,"outputTokens":25,"cacheReadTokens":10,"cacheWriteTokens":20,"cost":0.002}
// and "modelInfo":{"id":"..."}; its inputTokens includes the cache.
//
// Cline logs the request's cost, which is kept. Only these fields are read; the messages' text is never kept.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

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

std::int64_t count_of(yyjson_val* object, const char* key) { return nonneg(jint_key(object, key)); }

bool text_is(const char* text, std::string_view expected) { return text && std::string_view(text) == expected; }

// True when the request's input count includes its cache.
bool input_includes_cache(yyjson_val* metrics, yyjson_val* model_info) {
    const char* protocol = jstr(metrics, "apiProtocol");
    if (protocol && *protocol) return std::string_view(protocol) != "anthropic";
    const char* provider = jstr(model_info, "providerId");
    if (!provider || !*provider) return false;
    const std::string_view id = provider;
    if (id == "anthropic" || id == "claude-code") return false;
    if (id == "bedrock" || id == "vertex") {
        std::string model = jstr(model_info, "modelId") ? jstr(model_info, "modelId") : "";
        for (char& c : model) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        return model.find("claude") == std::string::npos && model.find("anthropic") == std::string::npos;
    }
    return true;
}

std::string model_of(const char* id) {
    if (!id || !*id) return "unknown";
    std::string model = id;
    std::string lower = model;
    for (char& c : lower) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return lower == "unknown" ? "unknown" : model;
}

class ClineReader {
public:
    ClineReader(std::string kind, std::string session, std::string path, std::int64_t fallback_ms)
        : kind_(std::move(kind)), session_(std::move(session)), path_(std::move(path)), fallback_ms_(fallback_ms) {}

    // One finished request. input excludes the cache here.
    void add(const std::string& where, std::int64_t input, std::int64_t output, std::int64_t cache_creation,
             std::int64_t cache_read, std::optional<double> cost, std::string model, yyjson_val* ts,
             const char* stamp) {
        UsageRecord record;
        record.source = Source::Cline;
        record.session_id = session_;
        record.input_tokens = input;
        record.output_tokens = output;
        record.cache_creation_tokens = cache_creation;
        record.cache_read_tokens = cache_read;
        const auto counted = billable(record);
        if (!counted) {
            warn(where + "token total overflowed");
            return;
        }
        if (*counted == 0) return;
        record.model = std::move(model);
        if (cost && *cost >= 0) record.stored_cost_usd = *cost;
        record.timestamp_ms = fallback_ms_;
        std::string id;
        if (const auto ms = jint(ts); ms && *ms > 0) {
            record.timestamp_ms = *ms;
            id = std::to_string(*ms);
        } else if (std::int64_t parsed = 0; stamp && parse_timestamp_ms(stamp, parsed)) {
            record.timestamp_ms = parsed;
            id = stamp;
        }
        if (!session_.empty() && !id.empty()) record.dedup_key = "cline:" + kind_ + ":" + session_ + ":" + id;
        record.sequence = static_cast<std::int64_t>(result_.records.size());
        result_.records.push_back(std::move(record));
    }

    void warn(std::string message) { result_.warnings.push_back({path_, std::move(message), WarningKind::Skipped}); }
    void note(std::string message) { result_.warnings.push_back({path_, std::move(message), WarningKind::Info}); }
    ParseResult& result() { return result_; }

private:
    std::string kind_;
    std::string session_;
    std::string path_;
    std::int64_t fallback_ms_;
    ParseResult result_;
};

void read_task(yyjson_val* root, ClineReader& reader) {
    std::size_t index = 0, max = 0;
    yyjson_val* event = nullptr;
    yyjson_arr_foreach(root, index, max, event) {
        if (!yyjson_is_obj(event) || !text_is(jstr(event, "type"), "say") ||
            !text_is(jstr(event, "say"), "api_req_started") || jbool(event, "partial")) {
            continue;
        }
        const char* text = jstr(event, "text");
        if (!text) continue;
        YyDoc inner = parse_json(text);
        yyjson_val* metrics = inner.root();
        // Not finished yet: the counts are written when the request ends.
        if (!metrics || !yyjson_is_obj(metrics) || !jobj(metrics, "tokensIn")) continue;
        const std::string where = "Event " + std::to_string(index + 1) + ": ";
        if (!named_counts_ok(metrics, {"tokensIn", "tokensOut", "cacheWrites", "cacheReads"})) {
            reader.warn(where + "unsupported token count");
            continue;
        }
        std::int64_t input = count_of(metrics, "tokensIn");
        const std::int64_t writes = count_of(metrics, "cacheWrites");
        const std::int64_t reads = count_of(metrics, "cacheReads");
        yyjson_val* model_info = jobj(event, "modelInfo");
        if (input_includes_cache(metrics, model_info)) {
            std::int64_t cache = reads;
            if (checked_add(cache, writes) && input >= cache) input -= cache;
        }
        reader.add(where, input, count_of(metrics, "tokensOut"), writes, reads, jreal_key(metrics, "cost"),
                   model_of(jstr(model_info, "modelId")), jobj(event, "ts"), nullptr);
    }
}

void read_cli_session(yyjson_val* messages, ClineReader& reader) {
    bool small_input_noted = false;
    std::size_t index = 0, max = 0;
    yyjson_val* message = nullptr;
    yyjson_arr_foreach(messages, index, max, message) {
        if (!yyjson_is_obj(message) || !text_is(jstr(message, "role"), "assistant")) continue;
        yyjson_val* metrics = jobj(message, "metrics");
        if (!metrics || !yyjson_is_obj(metrics)) continue;
        const std::string where = "Message " + std::to_string(index + 1) + ": ";
        if (!named_counts_ok(metrics, {"inputTokens", "outputTokens", "cacheReadTokens", "cacheWriteTokens"})) {
            reader.warn(where + "unsupported token count");
            continue;
        }
        const std::int64_t reads = count_of(metrics, "cacheReadTokens");
        const std::int64_t writes = count_of(metrics, "cacheWriteTokens");
        std::int64_t input = count_of(metrics, "inputTokens");
        // An input smaller than its cache counts was reported without them: kept as it is.
        std::int64_t cache = reads;
        if (checked_add(cache, writes) && input >= cache) {
            input -= cache;
        } else if (!small_input_noted) {
            reader.note(where + "input is smaller than its cache counts; counted as reported");
            small_input_noted = true;
        }
        reader.add(where, input, count_of(metrics, "outputTokens"), writes, reads, jreal_key(metrics, "cost"),
                   model_of(jstr(jobj(message, "modelInfo"), "id")), jobj(message, "ts"), jstr(message, "timestamp"));
    }
}

}  // namespace

ParseResult parse_cline_file(std::string_view text, std::string session_id, std::string path,
                             std::int64_t fallback_ms) {
    const bool task = path.size() >= 16 && path.compare(path.size() - 16, 16, "ui_messages.json") == 0;
    ClineReader reader(task ? "task" : "cli", std::move(session_id), path, fallback_ms);
    YyDoc doc = parse_json(text);
    yyjson_val* root = doc.root();
    yyjson_val* messages = task ? root : jobj(root, "messages");
    if (!messages || !yyjson_is_arr(messages)) {
        // Cline rewrites the file as the task goes on; one caught half written is read on the next scan.
        reader.warn(task ? "The task is not a JSON array" : "The session has no messages array");
        reader.result().unread = true;
        return std::move(reader.result());
    }
    if (task) {
        read_task(messages, reader);
    } else {
        read_cli_session(messages, reader);
    }
    return std::move(reader.result());
}

// The same task can be seen through two roots (an editor's folder and a configured one). Each request
// counts once.
std::vector<UsageRecord> dedup_cline(std::vector<UsageRecord> records) {
    std::unordered_set<std::string> seen;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source == Source::Cline && !record.dedup_key.empty() && !seen.insert(record.dedup_key).second) {
            continue;
        }
        kept.push_back(std::move(record));
    }
    return kept;
}

}  // namespace burndot
