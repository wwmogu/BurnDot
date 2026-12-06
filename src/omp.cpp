// oh-my-pi (omp) session transcripts: Pi-style JSONL with omp's own entry types. As omp's own stats tool
// counts them: each assistant message's usage and each model_usage entry (side-model calls such as titles,
// compaction and discarded turns). A task tool result's details.usage is the subagent's usage, which the
// subagent's own transcript already holds, so it is not read. Lines without a usage key are skipped before
// they are parsed, so tool output and message text are never decoded.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"
#include "sqlite_fields.hpp"

#include <algorithm>
#include <string_view>
#include <unordered_map>

namespace burndot {
namespace {

// True when the line has key as an object key ("key" then optional spaces then ':'), not inside a string.
// A key inside a JSON string is escaped (\"key\"), so its closing quote is preceded by a backslash.
bool has_key(std::string_view line, std::string_view quoted) {
    for (std::size_t at = line.find(quoted); at != std::string_view::npos; at = line.find(quoted, at + 1)) {
        std::size_t next = at + quoted.size();
        while (next < line.size() && json_space(line[next])) ++next;
        if (next < line.size() && line[next] == ':') return true;
    }
    return false;
}

std::int64_t count(yyjson_val* object, const char* key) { return nonneg(jint_key(object, key)); }

// 1 = usable row, 0 = nothing to count, -1 = a token count is not a supported integer.
int fill_usage(UsageRecord& record, yyjson_val* usage) {
    if (!usage || !yyjson_is_obj(usage)) return 0;
    if (!named_counts_ok(usage, {"input", "output", "cacheRead", "cacheWrite", "totalTokens", "reasoningTokens"}))
        return -1;
    yyjson_val* orchestration = jobj(usage, "orchestration");
    yyjson_val* ttl = jobj(usage, "cttl");
    if (orchestration && yyjson_is_obj(orchestration) &&
        !named_counts_ok(orchestration, {"input", "output", "cacheRead"}))
        return -1;
    if (ttl && yyjson_is_obj(ttl) && !named_counts_ok(ttl, {"ephemeral1h"})) return -1;
    // Orchestration tokens are billed provider-side tokens outside the conversation buckets: counted with them.
    record.input_tokens = count(usage, "input");
    record.output_tokens = count(usage, "output");
    record.cache_read_tokens = count(usage, "cacheRead");
    record.cache_creation_tokens = count(usage, "cacheWrite");
    std::int64_t parts = 0;
    if (!checked_add(record.input_tokens, count(orchestration, "input")) ||
        !checked_add(record.output_tokens, count(orchestration, "output")) ||
        !checked_add(record.cache_read_tokens, count(orchestration, "cacheRead")) ||
        !checked_add(parts, record.input_tokens) || !checked_add(parts, record.output_tokens) ||
        !checked_add(parts, record.cache_read_tokens) || !checked_add(parts, record.cache_creation_tokens))
        return -1;
    record.cache_creation_1h_tokens = std::min(count(ttl, "ephemeral1h"), record.cache_creation_tokens);
    record.reasoning_tokens = std::min(count(usage, "reasoningTokens"), record.output_tokens);
    const std::int64_t total = count(usage, "totalTokens");
    if (total > parts) record.unexplained_tokens = total - parts;
    yyjson_val* cost = jobj(usage, "cost");
    if (cost && yyjson_is_obj(cost)) {
        if (auto value = jreal_key(cost, "total"); value && *value >= 0) record.stored_cost_usd = *value;
    }
    return parts || record.unexplained_tokens || record.stored_cost_usd.value_or(0) > 0 ? 1 : 0;
}

std::int64_t entry_time(yyjson_val* root, yyjson_val* message, std::int64_t fallback_ms) {
    if (const char* text = jstr(root, "timestamp")) {
        std::int64_t parsed = 0;
        if (parse_timestamp_ms(text, parsed)) return parsed;
    }
    // message.timestamp is unix milliseconds; 0 means unknown.
    if (message) {
        if (auto ms = jint_key(message, "timestamp"); ms && *ms > 0) return *ms;
    }
    return fallback_ms;
}

}  // namespace

ParseResult parse_omp_jsonl(std::string_view text, std::string project, std::string path, std::int64_t fallback_ms) {
    ParseResult result;
    const bool closed = text.empty() || text.back() == '\n' || text.back() == '\r';
    int last_line = 0;
    for_each_line(text, [&](int, std::string_view) { ++last_line; });
    std::string session_id;
    for_each_line(text, [&](int line, std::string_view row) {
        const bool header = session_id.empty() && has_key(row, "\"cwd\"");
        if (!header && !has_key(row, "\"usage\"")) return;
        YyDoc doc = parse_json(row);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) {
            const bool torn = !closed && line == last_line;
            const char* why = torn ? "Torn last line was skipped" : "Line is not a JSON object";
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": " + why, torn ? WarningKind::Skipped : WarningKind::Info});
            return;
        }
        const char* type = jstr(root, "type");
        if (!type) return;
        const std::string_view kind = type;
        if (kind == "session") {
            if (const char* id = jstr(root, "id")) session_id = id;
            if (const char* cwd = jstr(root, "cwd"); cwd && *cwd) project = last_folder(cwd);
            return;
        }
        yyjson_val* message = nullptr;
        yyjson_val* usage = nullptr;
        const char* model = nullptr;
        if (kind == "message") {
            message = jobj(root, "message");
            const char* role = message ? jstr(message, "role") : nullptr;
            if (!role || std::string_view(role) != "assistant") return;
            usage = jobj(message, "usage");
            model = jstr(message, "model");
        } else if (kind == "model_usage") {
            usage = jobj(root, "usage");
            model = jstr(root, "model");
        } else {
            return;
        }
        UsageRecord record;
        record.source = Source::Omp;
        record.project = project;
        record.session_id = session_id;
        record.model = model && *model ? model : "unknown";
        record.timestamp_ms = entry_time(root, message, fallback_ms);
        const int filled = fill_usage(record, usage);
        if (filled < 0) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": unsupported token count", WarningKind::Skipped});
            return;
        }
        if (filled == 0) return;
        // Copies keep the entry id and timestamp: together they name one model call across files.
        if (const char* id = jstr(root, "id")) {
            const char* stamp = jstr(root, "timestamp");
            record.dedup_key = std::string(id) + "|" + (stamp ? stamp : "");
        }
        result.records.push_back(std::move(record));
    });
    return result;
}

std::vector<UsageRecord> dedup_omp(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> seen;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Omp || record.dedup_key.empty()) {
            kept.push_back(std::move(record));
            continue;
        }
        auto [it, fresh] = seen.emplace(record.dedup_key, kept.size());
        if (fresh) {
            kept.push_back(std::move(record));
            continue;
        }
        // A reset fork zeroes the cost it copies: keep the copy that still has its recorded cost.
        UsageRecord& first = kept[it->second];
        if (record.stored_cost_usd.value_or(0) > first.stored_cost_usd.value_or(0)) first = std::move(record);
    }
    return kept;
}

}  // namespace burndot
