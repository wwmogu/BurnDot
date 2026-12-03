// Google Antigravity (the app, the IDE and the agy CLI) writes one transcript per conversation:
// <store>/brain/<conversation id>/.system_generated/logs/transcript_full.jsonl, one step per line.
// A model's step carries its own usage:
//   {"step_index":3,"source":"MODEL","type":"PLANNER_RESPONSE","created_at":"...Z",
//    "model":"gemini-3.8-flash-high","input_tokens":702,"cache_read_tokens":300,"output_tokens":9}
// input_tokens excludes the cache read; output_tokens includes the thinking tokens. A step can be
// written again when it finishes, so the last line for a step_index wins. Lines without token
// fields (older agy builds, user and tool steps) are not usage.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <unordered_map>

namespace burndot {
namespace {

std::int64_t token_field(yyjson_val* object, const char* key) { return nonneg(jint_key(object, key)); }

std::optional<std::int64_t> billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens)) return std::nullopt;
    if (!checked_add(sum, record.output_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_read_tokens)) return std::nullopt;
    return sum;
}

bool has_usage(yyjson_val* root) {
    return jobj(root, "input_tokens") || jobj(root, "output_tokens") || jobj(root, "cache_read_tokens");
}

}  // namespace

ParseResult parse_antigravity_jsonl(std::string_view text, std::string session_id, std::string path,
                                    std::int64_t fallback_ms) {
    ParseResult result;
    const bool closed = text.empty() || text.back() == '\n' || text.back() == '\r';
    int last_line = 0;
    for_each_line(text, [&](int, std::string_view) { ++last_line; });

    std::unordered_map<std::string, std::size_t> by_step;
    for_each_line(text, [&](int line, std::string_view row) {
        YyDoc doc = parse_json(row);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) {
            const bool torn = !closed && line == last_line;
            const char* why = torn ? "Torn last line was skipped" : "Line is not a JSON object";
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": " + why, torn ? WarningKind::Skipped : WarningKind::Info});
            return;
        }
        const char* source = jstr(root, "source");
        if (!source || std::string_view(source) != "MODEL" || !has_usage(root)) return;
        if (!object_counts_ok(root)) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": unsupported token count", WarningKind::Skipped});
            return;
        }

        UsageRecord record;
        record.source = Source::Antigravity;
        record.session_id = session_id;
        const char* model = jstr(root, "model");
        record.model = model && *model ? model : "unknown";
        record.input_tokens = token_field(root, "input_tokens");
        record.cache_read_tokens = token_field(root, "cache_read_tokens");
        record.output_tokens = token_field(root, "output_tokens");
        record.timestamp_ms = fallback_ms;
        if (const char* created = jstr(root, "created_at")) {
            std::int64_t parsed = 0;
            if (parse_timestamp_ms(created, parsed)) record.timestamp_ms = parsed;
        }
        const auto counted = billable(record);
        if (!counted) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": token total overflowed", WarningKind::Skipped});
            return;
        }
        if (*counted == 0) return;

        const auto step = jint_key(root, "step_index");
        const std::string key = step ? std::to_string(*step) : "line" + std::to_string(line);
        if (step) record.sequence = *step;
        record.dedup_key = session_id.empty() ? std::string() : session_id + ":" + key;

        auto found = by_step.find(key);
        if (found != by_step.end()) {
            result.records[found->second] = std::move(record);
            return;
        }
        by_step.emplace(key, result.records.size());
        result.records.push_back(std::move(record));
    });
    return result;
}

// The same conversation can sit in more than one store (antigravity-backup holds copies). Each step
// is counted once: the copy with more tokens wins, so a copy cut off early does not undercount.
std::vector<UsageRecord> dedup_antigravity(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Antigravity || record.dedup_key.empty()) {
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
