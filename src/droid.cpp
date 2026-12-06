// Factory Droid keeps each session as <root>/<folder>/<id>.jsonl (the conversation, never read) and beside it
// <id>.settings.json, rewritten as the session goes on:
//   {"model":"custom:Claude-Sonnet-4-5-[Anthropic]","providerLock":"anthropic",
//    "providerLockTimestamp":"2026-11-20T01:00:00.000Z","autonomyMode":"auto-low",
//    "tokenUsage":{"inputTokens":1000,"outputTokens":200,"cacheCreationTokens":300,"cacheReadTokens":4000,
//                  "thinkingTokens":60,"totalTokens":5560}}
// tokenUsage holds the session's running totals, so a session is one record, dated when its provider was
// locked (the session's start) or, without that, when the file last changed. Input excludes the cache.
// Thinking is on top of the output count and is billed as output. A total above the parts is counted as
// unexplained tokens (in the total, not priced). Only these fields are read.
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

// "custom:Claude-Sonnet-4-5-[Anthropic]" -> "Claude-Sonnet-4-5": a custom model's prefix and the bracketed
// provider are dropped. Price lookup ignores case.
std::string model_name(const char* raw) {
    std::string_view text = raw ? raw : "";
    if (text.starts_with("custom:")) text.remove_prefix(7);
    std::string kept;
    int depth = 0;
    for (const char c : text) {
        if (c == '[') {
            ++depth;
        } else if (c == ']') {
            if (depth > 0) --depth;
        } else if (depth == 0) {
            kept.push_back(c);
        }
    }
    const auto first = kept.find_first_not_of(" \t-");
    if (first == std::string::npos) return "unknown";
    const auto last = kept.find_last_not_of(" \t-");
    return kept.substr(first, last - first + 1);
}

}  // namespace

ParseResult parse_droid_settings(std::string_view text, std::string session_id, std::string project, std::string path,
                                 std::int64_t fallback_ms) {
    ParseResult result;
    YyDoc doc = parse_json(text);
    yyjson_val* root = doc.root();
    if (!root || !yyjson_is_obj(root)) {
        // Droid rewrites the file as the session goes on; one caught half written is read on the next scan.
        result.warnings.push_back({path, "The session settings are not a JSON object", WarningKind::Skipped});
        result.unread = true;
        return result;
    }
    yyjson_val* usage = jobj(root, "tokenUsage");
    if (!usage || !yyjson_is_obj(usage)) return result;
    if (!object_counts_ok(usage)) {
        result.warnings.push_back({path, "Unsupported token count", WarningKind::Skipped});
        return result;
    }
    UsageRecord record;
    record.source = Source::Droid;
    record.session_id = std::move(session_id);
    record.project = std::move(project);
    record.input_tokens = count_of(usage, "inputTokens");
    record.output_tokens = count_of(usage, "outputTokens");
    record.cache_creation_tokens = count_of(usage, "cacheCreationTokens");
    record.cache_read_tokens = count_of(usage, "cacheReadTokens");
    const std::int64_t thinking = count_of(usage, "thinkingTokens");
    if (!checked_add(record.output_tokens, thinking)) {
        result.warnings.push_back({path, "Token total overflowed", WarningKind::Skipped});
        return result;
    }
    record.reasoning_tokens = thinking;
    const auto counted = billable(record);
    if (!counted) {
        result.warnings.push_back({path, "Token total overflowed", WarningKind::Skipped});
        return result;
    }
    const std::int64_t total = count_of(usage, "totalTokens");
    if (total > *counted) record.unexplained_tokens = total - *counted;
    if (*counted == 0 && record.unexplained_tokens == 0) return result;
    // The model is read from this file only, never guessed from the conversation beside it.
    record.model = model_name(jstr(root, "model"));
    record.timestamp_ms = fallback_ms;
    std::int64_t stamp = 0;
    if (const char* locked = jstr(root, "providerLockTimestamp"); locked && parse_timestamp_ms(locked, stamp)) {
        record.timestamp_ms = stamp;
    }
    if (!record.session_id.empty()) record.dedup_key = "droid:" + record.session_id;
    result.records.push_back(std::move(record));
    return result;
}

// A session can be in two folders or two roots (an archived copy). Its totals only grow, so the copy with
// the latest start counts, and between copies with the same start, the one with more tokens.
std::vector<UsageRecord> dedup_droid(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Droid || record.dedup_key.empty()) {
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
        const bool later = record.timestamp_ms > prior.timestamp_ms;
        const bool larger =
            record.timestamp_ms == prior.timestamp_ms && billable(record).value_or(0) + record.unexplained_tokens >
                                                             billable(prior).value_or(0) + prior.unexplained_tokens;
        if (later || larger) prior = std::move(record);
    }
    return kept;
}

}  // namespace burndot
