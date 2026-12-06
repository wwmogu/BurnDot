// GitHub Copilot CLI keeps one folder per session under ~/.copilot/session-state/<session id>/, with an
// events.jsonl of typed events {"type", "id", "timestamp", "data"}. Two kinds carry usage:
// - "session.usage_record": a receipt per model call, written by current versions:
//     {"type":"session.usage_record","id":"e7","timestamp":"...Z","data":{"usage":{"model":"claude-sonnet-4.5",
//      "inputTokens":1200,"outputTokens":80,"cacheReadTokens":1000,"cacheWriteTokens":0,"reasoningTokens":20,
//      "accounting":{"sourceSessionId":"s1","sequence":3}}}}
// - "session.shutdown": per-model totals of one run, in data.modelMetrics.<model>.usage with the same keys.
//   Older versions write only these. A resumed session ends each run with its own shutdown; the
//   session's credit total (totalNanoAiu) carries over between runs, but modelMetrics start again, so a
//   run without calls has empty modelMetrics. Each shutdown's totals are therefore counted.
// inputTokens includes the cached reads and writes; reasoningTokens is part of outputTokens. Receipts are
// counted, and a session's shutdown totals only when its file has no receipt, so no call counts twice. A
// receipt can be copied into another session's file (a resumed or forked session); its accounting id
// (source session and sequence) is the same in both, so it counts once across files.
// Nothing else in the file is read: prompts, replies and tool output are left alone.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <unordered_map>

namespace burndot {
namespace {

constexpr std::string_view kReceipt = "session.usage_record";
constexpr std::string_view kShutdown = "session.shutdown";

std::optional<std::int64_t> billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens)) return std::nullopt;
    if (!checked_add(sum, record.output_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_creation_tokens)) return std::nullopt;
    if (!checked_add(sum, record.cache_read_tokens)) return std::nullopt;
    return sum;
}

bool ends_with(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

// Copilot names models its own way: "claude-sonnet-4.5" for the price table's "claude-sonnet-4-5", and a
// "-1m" or "-1m-internal" suffix for the long-context variant, which is priced as the base model.
std::string copilot_model(std::string_view logged) {
    while (!logged.empty() && json_space(logged.front())) logged.remove_prefix(1);
    while (!logged.empty() && json_space(logged.back())) logged.remove_suffix(1);
    for (const std::string_view suffix : {std::string_view("-1m-internal"), std::string_view("-1m")}) {
        if (ends_with(logged, suffix)) {
            logged.remove_suffix(suffix.size());
            break;
        }
    }
    std::string model(logged);
    if (model.rfind("claude-", 0) == 0) std::replace(model.begin(), model.end(), '.', '-');
    return model;
}

class CopilotReader {
public:
    CopilotReader(std::string session_id, std::string path, std::int64_t fallback_ms)
        : session_id_(std::move(session_id)), path_(std::move(path)), fallback_ms_(fallback_ms) {}

    void event(yyjson_val* root, int line) {
        const char* type = jstr(root, "type");
        if (!type) return;
        const std::string_view kind(type);
        if (kind != kReceipt && kind != kShutdown) return;
        yyjson_val* data = jobj(root, "data");
        if (!data || !yyjson_is_obj(data)) return;
        std::int64_t when = fallback_ms_;
        if (const char* stamp = jstr(root, "timestamp")) {
            std::int64_t parsed = 0;
            if (parse_timestamp_ms(stamp, parsed)) when = parsed;
        }
        const char* id = jstr(root, "id");
        const std::string event_id = id && *id ? std::string(id) : "line" + std::to_string(line);
        const std::string where = "Line " + std::to_string(line) + ": ";

        if (kind == kReceipt) {
            yyjson_val* usage = jobj(data, "usage");
            if (!usage || !yyjson_is_obj(usage)) return;
            const char* model = jstr(usage, "model");
            std::string key = session_id_ + ":" + event_id;
            yyjson_val* accounting = jobj(usage, "accounting");
            const char* source = accounting ? jstr(accounting, "sourceSessionId") : nullptr;
            const std::int64_t sequence = accounting ? nonneg(jint_key(accounting, "sequence")) : 0;
            if (source && *source && sequence > 0)
                key = std::string("receipt:") + source + ":" + std::to_string(sequence);
            auto record = make_record(usage, model ? model : "", when, where);
            if (!record) return;
            record->dedup_key = std::move(key);
            receipts_.push_back(std::move(*record));
            return;
        }

        yyjson_val* metrics = jobj(data, "modelMetrics");
        if (!metrics || !yyjson_is_obj(metrics)) return;
        yyjson_obj_iter iter;
        yyjson_obj_iter_init(metrics, &iter);
        yyjson_val* name = nullptr;
        while ((name = yyjson_obj_iter_next(&iter))) {
            yyjson_val* entry = yyjson_obj_iter_get_val(name);
            yyjson_val* usage = entry && yyjson_is_obj(entry) ? jobj(entry, "usage") : nullptr;
            if (!usage || !yyjson_is_obj(usage)) continue;
            const char* model = yyjson_get_str(name);
            auto record = make_record(usage, model ? model : "", when, where);
            if (!record) continue;
            record->dedup_key = session_id_ + ":" + event_id + ":" + record->model;
            shutdowns_.push_back(std::move(*record));
        }
    }

    void warn(std::string message, WarningKind kind) { result_.warnings.push_back({path_, std::move(message), kind}); }

    ParseResult finish() {
        auto& rows = receipts_.empty() ? shutdowns_ : receipts_;
        for (std::size_t i = 0; i < rows.size(); ++i) rows[i].sequence = static_cast<std::int64_t>(i);
        result_.records = std::move(rows);
        return std::move(result_);
    }

private:
    std::optional<UsageRecord> make_record(yyjson_val* usage, std::string_view logged_model, std::int64_t when,
                                           const std::string& where) {
        // The usage also carries the call's premium-request cost (0.33, for example); only the counts must be
        // whole.
        if (!named_counts_ok(
                usage, {"inputTokens", "outputTokens", "cacheReadTokens", "cacheWriteTokens", "reasoningTokens"})) {
            warn(where + "unsupported token count", WarningKind::Skipped);
            return std::nullopt;
        }
        const std::int64_t input = nonneg(jint_key(usage, "inputTokens"));
        const std::int64_t output = nonneg(jint_key(usage, "outputTokens"));
        const std::int64_t cache_read = nonneg(jint_key(usage, "cacheReadTokens"));
        const std::int64_t cache_write = nonneg(jint_key(usage, "cacheWriteTokens"));
        const std::int64_t reasoning = nonneg(jint_key(usage, "reasoningTokens"));

        UsageRecord record;
        record.source = Source::Copilot;
        record.session_id = session_id_;
        record.timestamp_ms = when;
        record.model = copilot_model(logged_model);
        if (record.model.empty()) record.model = "unknown";
        // The prompt count includes the cache; what is left after both cache parts is the plain input.
        record.cache_read_tokens = std::min(cache_read, input);
        record.cache_creation_tokens = std::min(cache_write, input - record.cache_read_tokens);
        record.input_tokens = input - record.cache_read_tokens - record.cache_creation_tokens;
        record.output_tokens = output;
        record.reasoning_tokens = std::min(reasoning, output);
        const auto counted = billable(record);
        if (!counted) {
            warn(where + "token total overflowed", WarningKind::Skipped);
            return std::nullopt;
        }
        if (*counted == 0) return std::nullopt;
        return record;
    }

    std::string session_id_;
    std::string path_;
    std::int64_t fallback_ms_;
    ParseResult result_;
    std::vector<UsageRecord> receipts_;
    std::vector<UsageRecord> shutdowns_;
};

}  // namespace

ParseResult parse_copilot_events(std::string_view text, std::string session_id, std::string path,
                                 std::int64_t fallback_ms) {
    CopilotReader reader(std::move(session_id), path, fallback_ms);
    const bool closed = text.empty() || text.back() == '\n' || text.back() == '\r';
    int last_line = 0;
    for_each_line(text, [&](int, std::string_view) { ++last_line; });
    for_each_line(text, [&](int line, std::string_view row) {
        // Most events are prompts, replies and tool output; only the two usage kinds are parsed.
        if (row.find("session.usage_record") == std::string_view::npos &&
            row.find("session.shutdown") == std::string_view::npos)
            return;
        YyDoc doc = parse_json(row);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) {
            const bool torn = !closed && line == last_line;
            reader.warn("Line " + std::to_string(line) + ": " +
                            (torn ? "Torn last line was skipped" : "Line is not a JSON object"),
                        torn ? WarningKind::Skipped : WarningKind::Info);
            return;
        }
        reader.event(root, line);
    });
    return reader.finish();
}

// A receipt copied into a resumed or forked session's file has the same accounting id there; it counts
// once. Shutdown totals are keyed by session, event and model.
std::vector<UsageRecord> dedup_copilot(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Copilot || record.dedup_key.empty()) {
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
