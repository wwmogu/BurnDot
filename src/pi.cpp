// Every assistant message, usage entry, and compaction or branch_summary that
// carries usage is counted, including abandoned branches. Clones are deduped
// by entry id. Cost lives on message.cost (or usage.cost / the entry).
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <unordered_set>

namespace burndot {
namespace {

std::int64_t token_field(yyjson_val* object, const char* key) { return nonneg(jint_key(object, key)); }

void take_cost(UsageRecord& record, yyjson_val* cost) {
    if (record.stored_cost_usd || !cost || !yyjson_is_obj(cost)) return;
    if (auto total = jreal_key(cost, "total")) record.stored_cost_usd = *total;
}

// 1 = usable row, 0 = nothing to count, -1 = a token field is not a supported integer.
int fill_pi_usage(UsageRecord& record, yyjson_val* usage, yyjson_val* message, yyjson_val* root) {
    if (usage && yyjson_is_obj(usage)) {
        if (!object_counts_ok(usage)) return -1;
        record.input_tokens = token_field(usage, "input");
        record.output_tokens = token_field(usage, "output");
        record.cache_read_tokens = token_field(usage, "cacheRead");
        // cacheWrite1h is kept as a breakdown. It fills the write count only when cacheWrite is absent.
        // An explicit zero stays zero. Every Pi write is later priced at the ordinary write rate.
        const bool wrote = jobj(usage, "cacheWrite") != nullptr;
        record.cache_creation_tokens = wrote ? token_field(usage, "cacheWrite") : 0;
        const std::int64_t one_hour = token_field(usage, "cacheWrite1h");
        if (!wrote) record.cache_creation_tokens = one_hour;
        record.cache_creation_1h_tokens = one_hour;
        record.reasoning_tokens = token_field(usage, "reasoning");
        take_cost(record, jobj(usage, "cost"));
    }
    take_cost(record, message ? jobj(message, "cost") : nullptr);
    take_cost(record, jobj(root, "cost"));
    return record.input_tokens || record.output_tokens || record.cache_read_tokens || record.cache_creation_tokens ||
                   record.cache_creation_1h_tokens || record.stored_cost_usd.has_value()
               ? 1
               : 0;
}

std::int64_t entry_time(yyjson_val* root, yyjson_val* message, std::int64_t fallback_ms) {
    // The entry's own timestamp is the one that places the row. message.timestamp is
    // unix milliseconds and is used only when the entry has no timestamp.
    if (const char* text = jstr(root, "timestamp")) {
        std::int64_t parsed = 0;
        if (parse_timestamp_ms(text, parsed)) return parsed;
    }
    if (message) {
        if (auto ms = jint_key(message, "timestamp")) return *ms;
        if (const char* text = jstr(message, "timestamp")) {
            std::int64_t parsed = 0;
            if (parse_timestamp_ms(text, parsed)) return parsed;
        }
    }
    return fallback_ms;
}

}  // namespace

ParseResult parse_pi_jsonl(std::string_view text, std::string project, std::string path, std::int64_t fallback_ms) {
    ParseResult result;
    const bool closed = text.empty() || text.back() == '\n' || text.back() == '\r';
    int last_line = 0;
    for_each_line(text, [&](int, std::string_view) { ++last_line; });
    std::string session_id;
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
        const char* type = jstr(root, "type");
        if (!type) return;
        if (std::string_view(type) == "session") {
            if (const char* id = jstr(root, "id")) session_id = id;
            return;
        }
        yyjson_val* usage = nullptr;
        yyjson_val* message = jobj(root, "message");
        std::string model;
        const std::string_view kind = type;
        if (kind == "message") {
            if (!message || std::string_view(jstr(message, "role") ? jstr(message, "role") : "") != "assistant") return;
            usage = jobj(message, "usage");
            if (const char* found = jstr(message, "model")) model = found;
        } else if (kind == "usage" || kind == "compaction" || kind == "branch_summary") {
            usage = jobj(root, "usage");
            if (const char* found = jstr(root, "model")) model = found;
        } else {
            return;
        }
        UsageRecord record;
        record.source = Source::Pi;
        record.project = project;
        record.session_id = session_id;
        record.model = model.empty() ? "unknown" : model;
        record.timestamp_ms = entry_time(root, message, fallback_ms);
        if (const char* id = jstr(root, "id")) record.dedup_key = id;
        const int filled = fill_pi_usage(record, usage, message, root);
        if (filled < 0) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": unsupported token count", WarningKind::Skipped});
            return;
        }
        if (filled == 0) return;
        result.records.push_back(std::move(record));
    });
    return result;
}

std::vector<UsageRecord> dedup_pi(std::vector<UsageRecord> records) {
    std::unordered_set<std::string> seen;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Pi || record.dedup_key.empty()) {
            kept.push_back(std::move(record));
            continue;
        }
        if (!seen.insert(record.dedup_key).second) continue;
        kept.push_back(std::move(record));
    }
    return kept;
}

}  // namespace burndot
