// Kimi CLI and Kimi Code keep one wire.jsonl per session in <root>/sessions/<group>/<session>/, and Kimi
// Code one per sub-agent in <session>/agents/<agent>/. Only two kinds of line carry tokens:
// - Kimi Code: {"type":"usage.record","model":"kimi-code/kimi-for-coding","usageScope":"turn",
//     "usage":{"inputOther":3064,"output":76,"inputCacheRead":14848,"inputCacheCreation":0},"time":<ms>}
//   one per model request, written by the agent that made it (a sub-agent in its own file). The scope says
//   what asked: a turn, a prompt prediction, or the session itself (a compaction or a title); each is its
//   own request, so every scope counts.
// - Kimi CLI: {"timestamp":<seconds>,"message":{"type":"StatusUpdate","payload":{"message_id":"...",
//     "token_usage":{"input_other":100,"output":50,"input_cache_read":10,"input_cache_creation":20}}}}
//   one step each. The same step can be reported more than once, so a message id counts once. These lines
//   name no model: Kimi CLI keeps it in its config file, which can hold API keys and is never read, so the
//   model is "unknown" and flagged.
// input_other excludes the cache, which is counted on its own. A logged total above the parts is counted as
// unexplained tokens: in the total, not priced.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <cmath>
#include <unordered_map>

namespace burndot {
namespace {

std::optional<std::int64_t> billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens)) return std::nullopt;
    if (!checked_add(sum, record.output_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_read_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_creation_tokens)) return std::nullopt;
    return sum;
}

std::int64_t count_of(yyjson_val* usage, const char* key) { return nonneg(jint_key(usage, key)); }

}  // namespace

ParseResult parse_kimi_wire(std::string_view text, std::string project, std::string session_id, std::string path,
                            std::int64_t fallback_ms) {
    ParseResult result;
    const bool closed = text.empty() || text.back() == '\n' || text.back() == '\r';
    int last_line = 0;
    for_each_line(text, [&](int, std::string_view) { ++last_line; });
    for_each_line(text, [&](int line, std::string_view row) {
        // Prompts, replies and tool output are never parsed: only lines that name usage.
        if (row.find("\"usage.record\"") == std::string_view::npos &&
            row.find("\"token_usage\"") == std::string_view::npos) {
            return;
        }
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

        UsageRecord record;
        record.source = Source::Kimi;
        record.project = project;
        record.session_id = session_id;
        record.model = "unknown";
        record.timestamp_ms = fallback_ms;
        yyjson_val* usage = nullptr;
        std::int64_t total = 0;
        const char* type = jstr(root, "type");
        if (type && std::string_view(type) == "usage.record") {
            usage = jobj(root, "usage");
            if (!usage || !yyjson_is_obj(usage)) return;
            if (!object_counts_ok(usage)) {
                result.warnings.push_back({path, where + "unsupported token count", WarningKind::Skipped});
                return;
            }
            record.input_tokens = count_of(usage, "inputOther");
            record.output_tokens = count_of(usage, "output");
            record.cache_read_tokens = count_of(usage, "inputCacheRead");
            record.cache_creation_tokens = count_of(usage, "inputCacheCreation");
            if (const char* model = jstr(root, "model"); model && *model) {
                std::string_view name = model;
                // Kimi Code names the model with its own provider in front.
                if (name.starts_with("kimi-code/")) name.remove_prefix(10);
                if (!name.empty()) record.model = std::string(name);
            }
            if (const auto ms = jint_key(root, "time"); ms && *ms > 0) record.timestamp_ms = *ms;
        } else {
            yyjson_val* message = jobj(root, "message");
            const char* kind = jstr(message, "type");
            if (!kind || std::string_view(kind) != "StatusUpdate") return;
            yyjson_val* payload = jobj(message, "payload");
            usage = jobj(payload, "token_usage");
            if (!usage || !yyjson_is_obj(usage)) return;
            if (!object_counts_ok(usage)) {
                result.warnings.push_back({path, where + "unsupported token count", WarningKind::Skipped});
                return;
            }
            record.input_tokens = count_of(usage, "input_other");
            record.output_tokens = count_of(usage, "output");
            record.cache_read_tokens = count_of(usage, "input_cache_read");
            record.cache_creation_tokens = count_of(usage, "input_cache_creation");
            total = count_of(usage, "total");
            if (const auto seconds = jreal_key(root, "timestamp");
                seconds && std::isfinite(*seconds) && *seconds > 0 && *seconds < 1e11) {
                record.timestamp_ms = static_cast<std::int64_t>(std::llround(*seconds * 1000.0));
            }
            if (const char* id = jstr(payload, "message_id"); id && *id) {
                record.dedup_key = "kimi:" + record.session_id + ":" + id;
            }
        }
        const auto counted = billable(record);
        if (!counted) {
            result.warnings.push_back({path, where + "token total overflowed", WarningKind::Skipped});
            return;
        }
        // Counted in the total but not priced, as for Codex.
        if (total > *counted) record.unexplained_tokens = total - *counted;
        if (*counted == 0 && record.unexplained_tokens == 0) return;
        record.sequence = static_cast<std::int64_t>(result.records.size());
        result.records.push_back(std::move(record));
    });
    return result;
}

// A Kimi CLI step reported more than once counts once: the copy with more output wins, then the one with
// more priced tokens.
std::vector<UsageRecord> dedup_kimi(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Kimi || record.dedup_key.empty()) {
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
        const bool more_output = record.output_tokens > prior.output_tokens;
        const bool same_output = record.output_tokens == prior.output_tokens;
        if (more_output || (same_output && billable(record).value_or(0) > billable(prior).value_or(0))) {
            prior = std::move(record);
        }
    }
    return kept;
}

}  // namespace burndot
