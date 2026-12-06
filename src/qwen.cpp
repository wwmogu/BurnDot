// Qwen Code saves each chat as <root>/projects/<project>/chats/<session id>.jsonl, and moves an archived
// chat to chats/archive/. Every line is one record; only assistant records carry usage, in the Gemini
// API's usageMetadata shape:
//   {"uuid":"...","sessionId":"...","timestamp":"...Z","type":"assistant","model":"qwen3-coder-plus",
//    "usageMetadata":{"promptTokenCount":1000,"candidatesTokenCount":200,"cachedContentTokenCount":400,
//                     "thoughtsTokenCount":50,"totalTokenCount":1250}}
// The prompt count includes the cached part. Through an OpenAI-style API the candidates count is the whole
// completion, thinking included, and the total is prompt plus candidates; through the Gemini API the
// thinking (and a tool-use prompt) come on top, and the total says so. Only what the total adds beyond
// prompt and candidates is added. /branch copies a chat's records with their uuid into the new session
// (forkedFrom names the original), and an archived chat can be seen in both folders for a moment, so a
// record counts once by uuid.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <unordered_map>

namespace burndot {
namespace {

std::optional<std::int64_t> billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens)) return std::nullopt;
    if (!checked_add(sum, record.output_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_read_tokens)) return std::nullopt;
    return sum;
}

struct Split {
    std::int64_t input = 0;
    std::int64_t cache_read = 0;
    std::int64_t output = 0;
    std::int64_t reasoning = 0;
    std::int64_t unexplained = 0;  // in the total, but which part was the reply is unknown
};

// The token split of one usageMetadata object. Nothing when a sum overflows.
std::optional<Split> split_usage(yyjson_val* usage) {
    const auto prompt_field = jint_key(usage, "promptTokenCount");
    const auto candidates_field = jint_key(usage, "candidatesTokenCount");
    const std::int64_t prompt = nonneg(prompt_field);
    const std::int64_t total = nonneg(jint_key(usage, "totalTokenCount"));
    const std::int64_t thoughts = nonneg(jint_key(usage, "thoughtsTokenCount"));
    Split split;
    split.cache_read = std::min(nonneg(jint_key(usage, "cachedContentTokenCount")), prompt);
    split.input = prompt - split.cache_read;
    if (candidates_field) {
        const std::int64_t candidates = nonneg(candidates_field);
        split.output = total > prompt ? std::min(candidates, total - prompt) : candidates;
        // What the total holds beyond prompt and candidates: thinking first, the rest (a tool-use prompt) is
        // input.
        std::int64_t counted = prompt;
        if (!checked_add(counted, split.output)) return std::nullopt;
        const std::int64_t extra = total > counted ? total - counted : 0;
        const std::int64_t thinking = std::min(thoughts, extra);
        split.output += thinking;
        split.input += extra - thinking;
    } else if (total == 0) {
        // Only a thinking count.
        split.output = thoughts;
    } else if (prompt_field) {
        // No candidates count: the rest of the total is the reply, thinking included.
        split.output = total > prompt ? total - prompt : 0;
    } else {
        // Only a total: which part was the reply is unknown, so it is counted but not priced, as for Codex.
        split.unexplained = total;
    }
    split.reasoning = std::min(thoughts, split.output);
    return split;
}

}  // namespace

ParseResult parse_qwen_chat(std::string_view text, std::string project, std::string session_id, std::string path,
                            std::int64_t fallback_ms) {
    ParseResult result;
    const bool closed = text.empty() || text.back() == '\n' || text.back() == '\r';
    int last_line = 0;
    for_each_line(text, [&](int, std::string_view) { ++last_line; });
    for_each_line(text, [&](int line, std::string_view row) {
        // Most records are prompts, replies and tool output: only those that name usage are parsed.
        if (row.find("\"usageMetadata\"") == std::string_view::npos) return;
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
        const char* type = jstr(root, "type");
        if (!type || std::string_view(type) != "assistant") return;
        yyjson_val* usage = jobj(root, "usageMetadata");
        if (!usage || !yyjson_is_obj(usage)) return;
        if (!object_counts_ok(usage)) {
            result.warnings.push_back({path, where + "unsupported token count", WarningKind::Skipped});
            return;
        }
        const auto split = split_usage(usage);
        if (!split) {
            result.warnings.push_back({path, where + "token total overflowed", WarningKind::Skipped});
            return;
        }

        UsageRecord record;
        record.source = Source::Qwen;
        record.project = project;
        record.input_tokens = split->input;
        record.cache_read_tokens = split->cache_read;
        record.output_tokens = split->output;
        record.reasoning_tokens = split->reasoning;
        record.unexplained_tokens = split->unexplained;
        const auto counted = billable(record);
        if (!counted) {
            result.warnings.push_back({path, where + "token total overflowed", WarningKind::Skipped});
            return;
        }
        if (*counted == 0 && record.unexplained_tokens == 0) return;

        // A branched chat's copy names the original record and session.
        yyjson_val* forked = jobj(root, "forkedFrom");
        if (forked && !yyjson_is_obj(forked)) forked = nullptr;
        const char* uuid = forked ? jstr(forked, "messageUuid") : nullptr;
        if (!uuid || !*uuid) uuid = jstr(root, "uuid");
        const char* session = forked ? jstr(forked, "sessionId") : nullptr;
        if (!session || !*session) session = jstr(root, "sessionId");
        record.session_id = session && *session ? std::string(session) : session_id;
        const char* model = jstr(root, "model");
        record.model = model && *model ? model : "unknown";
        record.timestamp_ms = fallback_ms;
        if (const char* stamp = jstr(root, "timestamp")) {
            std::int64_t parsed = 0;
            if (parse_timestamp_ms(stamp, parsed)) record.timestamp_ms = parsed;
        }
        if (uuid && *uuid) record.dedup_key = std::string("qwen:") + uuid;
        record.sequence = static_cast<std::int64_t>(result.records.size());
        result.records.push_back(std::move(record));
    });
    return result;
}

// The same record can be in a chat and in a branch of it, or in chats/ and chats/archive/ while Qwen Code
// moves the file. Each counts once: the copy with more tokens wins, then the first one read.
std::vector<UsageRecord> dedup_qwen(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Qwen || record.dedup_key.empty()) {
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
