// Codebuff (formerly Manicode) keeps each chat as one JSON array,
// <channel root>/projects/<project>/chats/<chat id>/chat-messages.json, rewritten as the chat goes on. The
// channel roots are ~/.config/manicode, manicode-dev and manicode-staging; a chat id is the start time
// (2026-11-20T01-00-00.000Z). An assistant message ("variant":"ai", "agent" or "assistant") carries its
// call's usage in one of three places, read in this order:
//   metadata.usage, metadata.codebuff.usage, or the last assistant entry with usage in
//   metadata.runState.sessionState.mainAgentState.messageHistory[].providerOptions(.codebuff).usage
// Count names vary by provider (inputTokens, input_tokens, promptTokens, prompt_tokens; outputTokens,
// completionTokens, ...). Anthropic-style cache counts (cacheReadInputTokens, cacheCreationInputTokens) are
// beside the input; OpenAI-style cached tokens (promptTokensDetails.cachedTokens) are inside the prompt count
// and are split out. The Vercel AI SDK's cachedInputTokens is inside inputTokens for OpenAI-style providers
// and beside it for Anthropic: it is split out when the total says so (total = input + output), or without
// a total when the model is not a Claude model. reasoningTokens is part of the output. A total above the
// parts is counted as unexplained tokens (in the total, not priced).
// Credits are not read: the cost is the model's API price. Only these fields are read; the messages' text is
// never kept.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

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

bool text_is(const char* text, std::string_view expected) { return text && std::string_view(text) == expected; }

// Every count named is a whole number when present. Usage objects also carry credits and costs, which
// are not counts.
bool counts_ok(yyjson_val* object, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        yyjson_val* value = jobj(object, key);
        if (value && !yyjson_is_null(value) && !jint(value)) return false;
    }
    return true;
}

// The first of these keys that is present.
std::int64_t first_count(yyjson_val* object, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        if (jobj(object, key)) return nonneg(jint_key(object, key));
    }
    return 0;
}

struct Counts {
    std::int64_t input = 0;
    std::int64_t output = 0;
    std::int64_t cache_creation = 0;
    std::int64_t cache_read = 0;
    std::int64_t total = 0;
    std::int64_t reasoning = 0;
    // The AI SDK's cachedInputTokens, placed by place_sdk_cache once the model is known.
    std::int64_t sdk_cached = 0;
    const char* model = nullptr;
    bool bad = false;

    bool any() const {
        return input > 0 || output > 0 || cache_creation > 0 || cache_read > 0 || total > 0 || sdk_cached > 0;
    }
};

Counts read_usage(yyjson_val* usage) {
    Counts counts;
    if (!usage || !yyjson_is_obj(usage)) return counts;
    yyjson_val* details = jobj(usage, "promptTokensDetails");
    if (!details) details = jobj(usage, "prompt_tokens_details");
    if (!counts_ok(usage, {"inputTokens",
                           "input_tokens",
                           "promptTokens",
                           "prompt_tokens",
                           "outputTokens",
                           "output_tokens",
                           "completionTokens",
                           "completion_tokens",
                           "cacheReadInputTokens",
                           "cache_read_input_tokens",
                           "cacheCreationInputTokens",
                           "cache_creation_input_tokens",
                           "cacheCreationTokens",
                           "cache_creation_tokens",
                           "totalTokens",
                           "total_tokens",
                           "total",
                           "reasoningTokens",
                           "reasoning_tokens",
                           "cachedInputTokens",
                           "cached_input_tokens"}) ||
        !counts_ok(details, {"cachedTokens", "cached_tokens"})) {
        counts.bad = true;
        return counts;
    }
    counts.output = first_count(usage, {"outputTokens", "output_tokens", "completionTokens", "completion_tokens"});
    counts.cache_creation = first_count(usage, {"cacheCreationInputTokens", "cache_creation_input_tokens",
                                                "cacheCreationTokens", "cache_creation_tokens"});
    counts.total = first_count(usage, {"totalTokens", "total_tokens", "total"});
    counts.model = jstr(usage, "model");
    counts.reasoning = std::min(counts.output, first_count(usage, {"reasoningTokens", "reasoning_tokens"}));
    if (jobj(usage, "inputTokens") || jobj(usage, "input_tokens")) {
        counts.input = first_count(usage, {"inputTokens", "input_tokens"});
        counts.cache_read = first_count(usage, {"cacheReadInputTokens", "cache_read_input_tokens"});
        counts.sdk_cached = first_count(usage, {"cachedInputTokens", "cached_input_tokens"});
    } else {
        // An OpenAI-style prompt count includes its cached part.
        const std::int64_t prompt = first_count(usage, {"promptTokens", "prompt_tokens"});
        const std::int64_t cached = std::min(prompt, first_count(details, {"cachedTokens", "cached_tokens"}));
        counts.input = prompt - cached;
        counts.cache_read = cached + first_count(usage, {"cacheReadInputTokens", "cache_read_input_tokens"});
    }
    return counts;
}

bool claude_model(const char* model) {
    if (!model) return false;
    std::string lower = model;
    for (char& c : lower) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return lower.find("claude") != std::string::npos || lower.find("anthropic") != std::string::npos;
}

void place_sdk_cache(Counts& counts, const char* model) {
    if (counts.sdk_cached == 0) return;
    std::int64_t plain = counts.input;
    const bool sums = checked_add(plain, counts.output) && counts.total > 0 && counts.total == plain;
    const bool inside = counts.input >= counts.sdk_cached && (counts.total > 0 ? sums : !claude_model(model));
    if (inside) counts.input -= counts.sdk_cached;
    if (!checked_add(counts.cache_read, counts.sdk_cached)) counts.bad = true;
    counts.sdk_cached = 0;
}

// The newest assistant entry in a stashed run state that has usage. A message that spans several calls (a
// tool loop) stashes only its final state here, so earlier calls in it are not seen; CodeBurn reads the same
// entry, and ccusage the newest value of each field, which is the same entry when it has them all.
Counts read_run_state(yyjson_val* metadata) {
    yyjson_val* history =
        jobj(jobj(jobj(jobj(metadata, "runState"), "sessionState"), "mainAgentState"), "messageHistory");
    if (!history || !yyjson_is_arr(history)) return {};
    for (std::size_t i = yyjson_arr_size(history); i-- > 0;) {
        yyjson_val* entry = yyjson_arr_get(history, i);
        if (!yyjson_is_obj(entry) || !text_is(jstr(entry, "role"), "assistant")) continue;
        yyjson_val* options = jobj(entry, "providerOptions");
        if (!options || !yyjson_is_obj(options)) continue;
        Counts counts = read_usage(jobj(options, "usage"));
        yyjson_val* codebuff = jobj(options, "codebuff");
        if (!counts.bad && !counts.any()) counts = read_usage(jobj(codebuff, "usage"));
        if (const char* model = jstr(codebuff, "model"); model && *model) counts.model = model;
        if (counts.bad || counts.any()) return counts;
    }
    return {};
}

// A number is seconds or milliseconds since 1970; text is RFC 3339.
bool time_of(yyjson_val* value, std::int64_t& out) {
    if (!value) return false;
    if (yyjson_is_str(value)) return parse_timestamp_ms(yyjson_get_str(value), out);
    const auto number = jint(value);
    if (!number || *number <= 0) return false;
    out = *number < 100'000'000'000 ? *number * 1000 : *number;
    return true;
}

// "2026-11-20T01-00-00.000Z" -> 2026-11-20T01:00:00.000Z.
bool chat_time(std::string chat_id, std::int64_t& out) {
    const auto t = chat_id.find('T');
    if (t == std::string::npos) return false;
    for (int dashes = 0, i = static_cast<int>(t); dashes < 2 && i < static_cast<int>(chat_id.size()); ++i) {
        if (chat_id[static_cast<std::size_t>(i)] == '-') {
            chat_id[static_cast<std::size_t>(i)] = ':';
            ++dashes;
        }
    }
    return parse_timestamp_ms(chat_id, out);
}

}  // namespace

ParseResult parse_codebuff_chat(std::string_view text, std::string session_id, std::string project, std::string path,
                                std::int64_t fallback_ms) {
    ParseResult result;
    YyDoc doc = parse_json(text);
    yyjson_val* root = doc.root();
    if (!root || !yyjson_is_arr(root)) {
        // Codebuff rewrites the file as the chat goes on; one caught half written is read on the next scan.
        result.warnings.push_back({path, "The chat is not a JSON array", WarningKind::Skipped});
        result.unread = true;
        return result;
    }
    std::int64_t chat_started = fallback_ms;
    chat_time(session_id.substr(session_id.rfind('/') + 1), chat_started);
    std::size_t index = 0, max = 0;
    yyjson_val* message = nullptr;
    yyjson_arr_foreach(root, index, max, message) {
        if (!yyjson_is_obj(message)) continue;
        const char* variant = jstr(message, "variant");
        if (!variant) variant = jstr(message, "role");
        if (!text_is(variant, "ai") && !text_is(variant, "agent") && !text_is(variant, "assistant")) continue;
        yyjson_val* metadata = jobj(message, "metadata");
        if (!metadata || !yyjson_is_obj(metadata)) continue;
        Counts counts = read_usage(jobj(metadata, "usage"));
        if (!counts.bad && !counts.any()) counts = read_usage(jobj(jobj(metadata, "codebuff"), "usage"));
        if (!counts.bad && !counts.any()) counts = read_run_state(metadata);
        const std::string where = "Message " + std::to_string(index + 1) + ": ";
        const char* model = jstr(metadata, "model");
        if (!model || !*model) model = counts.model;
        if (!counts.bad) place_sdk_cache(counts, model);
        if (counts.bad) {
            result.warnings.push_back({path, where + "unsupported token count", WarningKind::Skipped});
            continue;
        }
        if (!counts.any()) continue;
        UsageRecord record;
        record.source = Source::Codebuff;
        record.session_id = session_id;
        record.project = project;
        record.input_tokens = counts.input;
        record.output_tokens = counts.output;
        record.cache_creation_tokens = counts.cache_creation;
        record.cache_read_tokens = counts.cache_read;
        record.reasoning_tokens = counts.reasoning;
        const auto counted = billable(record);
        if (!counted) {
            result.warnings.push_back({path, where + "token total overflowed", WarningKind::Skipped});
            continue;
        }
        if (counts.total > *counted) record.unexplained_tokens = counts.total - *counted;
        record.model = model && *model ? model : "unknown";
        record.timestamp_ms = chat_started;
        if (!time_of(jobj(message, "timestamp"), record.timestamp_ms) &&
            !time_of(jobj(message, "createdAt"), record.timestamp_ms)) {
            time_of(jobj(metadata, "timestamp"), record.timestamp_ms);
        }
        // Without an id, the message's place in the chat names it.
        const char* id = jstr(message, "id");
        record.dedup_key = "codebuff:" + session_id + ":" + (id && *id ? std::string(id) : "#" + std::to_string(index));
        record.sequence = static_cast<std::int64_t>(result.records.size());
        result.records.push_back(std::move(record));
    }
    return result;
}

// A chat is one file, but the same channel can be reached through two configured roots. Each message
// counts once.
std::vector<UsageRecord> dedup_codebuff(std::vector<UsageRecord> records) {
    std::unordered_set<std::string> seen;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source == Source::Codebuff && !record.dedup_key.empty() && !seen.insert(record.dedup_key).second) {
            continue;
        }
        kept.push_back(std::move(record));
    }
    return kept;
}

}  // namespace burndot
