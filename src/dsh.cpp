// Counting rule: one row per turn+step (compaction uses its own seq).
// Rank, highest wins: settled data.usage on assistant/message, then a message
// whose only usage is the last stream "usage" item, then assistant/attempt,
// then assistant/chunk. A fork counts only events with seq after the last
// session/end-seed whose data.inherited is true. A seeded file with no such
// marker is skipped. An end-seed without inherited does not drop earlier events.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"

#include "json_util.hpp"

#include <unordered_map>

namespace burndot {
namespace {

std::int64_t token_field(yyjson_val* object, const char* key) { return nonneg(jint_key(object, key)); }

std::optional<std::int64_t> billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens)) return std::nullopt;
    if (!checked_add(sum, record.output_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_creation_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_read_tokens)) return std::nullopt;
    return sum;
}

// Last stream item whose type is exactly "usage". Nested usage on other item types is ignored.
yyjson_val* last_stream_usage(yyjson_val* data) {
    if (!data) return nullptr;
    yyjson_val* stream = jobj(data, "stream");
    if (!stream || !yyjson_is_arr(stream)) return nullptr;
    yyjson_val* last = nullptr;
    size_t index = 0;
    size_t max = 0;
    yyjson_val* item = nullptr;
    yyjson_arr_foreach(stream, index, max, item) {
        if (!yyjson_is_obj(item)) continue;
        const char* type = jstr(item, "type");
        if (!type || std::string_view(type) != "usage") continue;
        yyjson_val* nested = jobj(item, "usage");
        if (nested && yyjson_is_obj(nested)) last = nested;
    }
    return last;
}

void apply_usage(UsageRecord& record, yyjson_val* usage) {
    record.input_tokens = token_field(usage, "inputTokens");
    record.output_tokens = token_field(usage, "outputTokens");
    record.cache_read_tokens = token_field(usage, "cacheReadTokens");
    record.cache_creation_tokens = token_field(usage, "cacheWriteTokens");
    record.reasoning_tokens = token_field(usage, "reasoningTokens");
}

std::string step_key(yyjson_val* data, std::int64_t seq) {
    const auto turn = jint_key(data, "turn");
    const auto step = jint_key(data, "step");
    if (turn && step) return std::to_string(*turn) + ":" + std::to_string(*step);
    if (const char* id = jstr(data, "messageId")) return id;
    if (const char* id = jstr(data, "id")) return id;
    return "#" + std::to_string(seq);
}

struct Pending {
    UsageRecord record;
    int rank = 0;
    bool settled = false;
};

}  // namespace

ParseResult parse_dsh_jsonl(std::string_view text, std::string project, std::string session_id, std::string path,
                            std::int64_t fallback_ms) {
    ParseResult result;
    const bool closed = text.empty() || text.back() == '\n' || text.back() == '\r';
    int last_line = 0;
    for_each_line(text, [&](int, std::string_view) { ++last_line; });

    bool seeded = false;
    bool saw_inherited_cut = false;
    std::int64_t cut_seq = -1;
    std::string model;
    std::string provider;
    std::unordered_map<std::string, Pending> rows;
    std::vector<std::string> order;

    // The cut is known before any winner is chosen, so a pre-cut row cannot beat a later one and then be deleted.
    for_each_line(text, [&](int, std::string_view row) {
        YyDoc doc = parse_json(row);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) return;
        const char* type = jstr(root, "type");
        if (!type) return;
        if (std::string_view(type) == "session") {
            seeded = jbool(root, "isSeeded");
            return;
        }
        if (std::string_view(type) != "session/end-seed") return;
        yyjson_val* data = jobj(root, "data");
        if (!data || !jbool(data, "inherited")) return;
        auto seq = jint_key(root, "seq");
        if (!seq) return;
        saw_inherited_cut = true;
        cut_seq = *seq;
    });

    auto remember = [&](const std::string& key, UsageRecord record, int rank, bool settled) {
        auto it = rows.find(key);
        if (it == rows.end()) {
            order.push_back(key);
            rows.emplace(key, Pending{std::move(record), rank, settled});
            return;
        }
        if (it->second.settled && rank < 3) return;
        if (rank < it->second.rank) return;
        it->second.record = std::move(record);
        it->second.rank = rank;
        it->second.settled = it->second.settled || settled;
    };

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
        const std::string_view kind = type;
        if (kind == "session") {
            if (const char* id = jstr(root, "id")) session_id = id;
            seeded = jbool(root, "isSeeded");
            return;
        }
        const bool seq_present = jobj(root, "seq") != nullptr;
        const auto seq_value = jint_key(root, "seq");
        if (seq_present && !seq_value) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": unsupported sequence number", WarningKind::Skipped});
            return;
        }
        const std::int64_t seq = seq_value.value_or(0);
        yyjson_val* data = jobj(root, "data");
        if (kind == "session/end-seed") {
            if (data && jbool(data, "inherited")) {
                saw_inherited_cut = true;
                cut_seq = seq;
            }
            return;
        }
        if (kind == "request/header" && data) {
            yyjson_val* config = nullptr;
            if (yyjson_val* header = jobj(data, "header")) config = jobj(header, "config");
            if (!config) config = jobj(data, "config");
            if (config) {
                if (const char* found = jstr(config, "model")) model = found;
                if (const char* found = jstr(config, "provider")) provider = found;
            } else {
                if (const char* found = jstr(data, "model")) model = found;
                if (const char* found = jstr(data, "provider")) provider = found;
            }
            return;
        }

        const bool message = kind == "assistant/message";
        const bool attempt = kind == "assistant/attempt";
        const bool chunk = kind == "assistant/chunk";
        const bool summary = kind == "compaction/summary";
        if (!message && !attempt && !chunk && !summary) return;

        yyjson_val* usage = nullptr;
        bool settled = false;
        int rank = 0;
        std::string row_model = model.empty() ? "unknown" : model;
        std::string row_provider = provider;
        if (summary) {
            usage = data ? jobj(data, "usage") : nullptr;
            settled = usage && yyjson_is_obj(usage);
            rank = 3;
            if (data) {
                if (const char* found = jstr(data, "model")) row_model = found;
                if (const char* found = jstr(data, "provider")) row_provider = found;
            }
        } else if (data) {
            yyjson_val* top = jobj(data, "usage");
            const bool top_usage = top && yyjson_is_obj(top);
            // Only a message's own top-level usage is a settled count. A chunk or attempt cannot outrank it.
            if (message && top_usage) {
                usage = top;
                settled = true;
                rank = 3;
            } else if (message) {
                usage = last_stream_usage(data);
                rank = 2;
            } else if (attempt) {
                usage = top_usage ? top : last_stream_usage(data);
                rank = 1;
            } else if (chunk) {
                usage = top_usage ? top : last_stream_usage(data);
                rank = 0;
            }
        }
        if (!usage) return;
        if (saw_inherited_cut && seq <= cut_seq) return;
        if (!object_counts_ok(usage)) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": unsupported token count", WarningKind::Skipped});
            return;
        }
        UsageRecord record;
        record.source = Source::Dsh;
        record.project = project;
        record.session_id = session_id;
        record.model = row_model.empty() ? "unknown" : row_model;
        record.route_provider = row_provider;
        record.sequence = seq;
        record.dedup_key = session_id + ":" + std::to_string(seq);
        if (auto ms = jint_key(root, "time"))
            record.timestamp_ms = *ms;
        else
            record.timestamp_ms = fallback_ms;
        apply_usage(record, usage);
        const auto counted = billable(record);
        if (!counted) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line) + ": token total overflowed", WarningKind::Skipped});
            return;
        }
        if (*counted == 0) return;
        const std::string key = summary ? "c:" + std::to_string(seq) : step_key(data, seq);
        remember(key, std::move(record), rank, settled);
    });

    if (seeded && !saw_inherited_cut) {
        result.warnings.push_back({path, "Fork log has no session/end-seed marker; skipped", WarningKind::Skipped});
        return result;
    }
    for (const auto& key : order) result.records.push_back(std::move(rows[key].record));
    return result;
}

std::vector<UsageRecord> dedup_dsh(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    for (auto& record : records) {
        if (record.source != Source::Dsh || record.dedup_key.empty()) {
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
        const auto next_bill = billable(record).value_or(0);
        const auto prior_bill = billable(prior).value_or(0);
        if (next_bill > prior_bill || (next_bill == prior_bill && record.output_tokens > prior.output_tokens)) {
            prior = std::move(record);
        }
    }
    return kept;
}

}  // namespace burndot
