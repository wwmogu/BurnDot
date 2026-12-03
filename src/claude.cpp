#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <unordered_map>
#include <utility>

namespace burndot {
namespace {

bool more_complete(const UsageRecord& candidate, const UsageRecord& kept) {
    if (candidate.output_tokens != kept.output_tokens) return candidate.output_tokens > kept.output_tokens;
    const auto sum = [](const UsageRecord& record) { return classified_tokens(record); };
    if (sum(candidate) != sum(kept)) return sum(candidate) > sum(kept);
    const bool candidate_cost = candidate.stored_cost_usd.has_value();
    const bool kept_cost = kept.stored_cost_usd.has_value();
    if (candidate_cost != kept_cost) return candidate_cost;
    if (candidate.timestamp_ms != kept.timestamp_ms) return candidate.timestamp_ms > kept.timestamp_ms;
    return false;
}

std::string session_from_path(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    const auto dot = name.rfind('.');
    if (dot != std::string::npos) name.resize(dot);
    return name;
}

}  // namespace

std::vector<UsageRecord> dedup_claude(std::vector<UsageRecord> records) {
    std::vector<UsageRecord> kept;
    std::unordered_map<std::string, std::size_t> index;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Claude || record.dedup_key.empty()) {
            kept.push_back(std::move(record));
            continue;
        }
        if (auto it = index.find(record.dedup_key); it == index.end()) {
            index.emplace(record.dedup_key, kept.size());
            kept.push_back(std::move(record));
        } else if (more_complete(record, kept[it->second])) {
            kept[it->second] = std::move(record);
        }
    }
    return kept;
}

ParseResult parse_claude_jsonl(std::string_view text, std::string project, std::string path, std::int64_t fallback_ms) {
    ParseResult result;
    int bad_lines = 0;
    int missing_time = 0;
    for_each_line(text, [&](int line_no, std::string_view line) {
        // Short lines still go through the parser so a corrupt row is reported.
        // Long rows without a usage object are the bulk of a Claude transcript.
        if (line.size() >= 256 && line.find("\"usage\"") == std::string_view::npos) return;
        YyDoc doc = parse_json(line);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) {
            ++bad_lines;
            return;
        }
        if (jbool(root, "isApiErrorMessage")) return;
        const char* type = jstr(root, "type");
        if (type && std::string_view(type) != "assistant" && std::string_view(type) != "") return;
        yyjson_val* message = jobj(root, "message");
        yyjson_val* usage = message ? jobj(message, "usage") : nullptr;
        if (!usage) return;
        if (!object_counts_ok(usage)) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line_no) + ": unsupported token count", WarningKind::Skipped});
            return;
        }

        UsageRecord record;
        record.source = Source::Claude;
        record.project = project;
        record.source_path = path;
        record.input_tokens = nonneg(jint_key(usage, "input_tokens"));
        record.output_tokens = nonneg(jint_key(usage, "output_tokens"));
        record.cache_creation_tokens = nonneg(jint_key(usage, "cache_creation_input_tokens"));
        record.cache_read_tokens = nonneg(jint_key(usage, "cache_read_input_tokens"));
        if (yyjson_val* split = jobj(usage, "cache_creation")) {
            const auto one_hour = nonneg(jint_key(split, "ephemeral_1h_input_tokens"));
            const auto five_minute = nonneg(jint_key(split, "ephemeral_5m_input_tokens"));
            if (record.cache_creation_tokens == 0) {
                std::int64_t combined = five_minute;
                if (!checked_add(combined, one_hour)) {
                    result.warnings.push_back(
                        {path, "Line " + std::to_string(line_no) + ": token total overflowed", WarningKind::Skipped});
                    return;
                }
                record.cache_creation_tokens = combined;
            }
            record.cache_creation_1h_tokens = one_hour;
        }
        if (record.cache_creation_1h_tokens > record.cache_creation_tokens) {
            record.cache_creation_1h_tokens = record.cache_creation_tokens;
        }
        const bool any_tokens =
            record.input_tokens || record.output_tokens || record.cache_creation_tokens || record.cache_read_tokens;
        auto read_cost = [](yyjson_val* object) -> std::optional<double> {
            if (auto usd = jreal_key(object, "costUSD")) return usd;
            if (auto snake = jreal_key(object, "cost_usd")) return snake;
            return std::nullopt;
        };
        if (auto root_cost = read_cost(root))
            record.stored_cost_usd = root_cost;
        else if (auto message_cost = read_cost(message))
            record.stored_cost_usd = message_cost;
        if (!any_tokens && !record.stored_cost_usd) return;

        if (const char* model = message ? jstr(message, "model") : nullptr) record.model = model;
        if (record.model.empty()) record.model = "unknown";
        if (const char* session_camel = jstr(root, "sessionId"))
            record.session_id = session_camel;
        else if (const char* session_snake = jstr(root, "session_id"))
            record.session_id = session_snake;
        else
            record.session_id = session_from_path(path);

        const char* message_id = message ? jstr(message, "id") : nullptr;
        const char* request_id = jstr(root, "requestId");
        if (!request_id) request_id = jstr(root, "request_id");
        if (message_id && request_id)
            record.dedup_key = std::string(message_id) + ":" + request_id;
        else if (message_id)
            record.dedup_key = message_id;

        const char* timestamp = jstr(root, "timestamp");
        if (!timestamp || !parse_timestamp_ms(timestamp, record.timestamp_ms)) {
            if (fallback_ms > 0) {
                record.timestamp_ms = fallback_ms;
                ++missing_time;
            } else {
                ++missing_time;
                return;
            }
        }
        result.records.push_back(std::move(record));
    });
    if (bad_lines > 0) {
        result.warnings.push_back(
            {path, "Skipped " + std::to_string(bad_lines) + " unreadable JSON lines", WarningKind::Skipped});
    }
    if (missing_time > 0) {
        result.warnings.push_back(
            {path, std::to_string(missing_time) + " Claude entries had no usable timestamp", WarningKind::Info});
    }
    return result;
}

}  // namespace burndot
