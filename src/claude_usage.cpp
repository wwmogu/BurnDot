#include "burndot/claude_usage.hpp"

#include "burndot/time.hpp"
#include "json_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace burndot {

namespace {

constexpr std::int64_t kWeekMinutes = 7 * 24 * 60;

std::optional<double> number_key(yyjson_val* object, const char* key) {
    yyjson_val* value = yyjson_obj_get(object, key);
    if (!value || !yyjson_is_num(value)) return std::nullopt;
    const double number = yyjson_get_num(value);
    if (!std::isfinite(number)) return std::nullopt;
    return number;
}

// resets_at is ISO 8601 today; Unix seconds or milliseconds are taken too.
std::int64_t reset_ms(yyjson_val* object) {
    yyjson_val* value = yyjson_obj_get(object, "resets_at");
    std::int64_t at = 0;
    if (value && yyjson_is_str(value)) {
        if (!parse_timestamp_ms(yyjson_get_str(value), at)) return 0;
        return std::max<std::int64_t>(0, at);
    }
    if (value && yyjson_is_num(value)) {
        const double number = yyjson_get_num(value);
        if (!std::isfinite(number) || number <= 0 || number > 1e15) return 0;
        at = static_cast<std::int64_t>(number);
        return at < 100000000000LL ? at * 1000 : at;
    }
    return 0;
}

std::optional<LimitSnapshot> window_limit(yyjson_val* window, const char* precise, const char* plain,
                                          std::int64_t now_ms) {
    if (!window || !yyjson_is_obj(window)) return std::nullopt;
    auto used = number_key(window, precise);
    if (!used) used = number_key(window, plain);
    if (!used) return std::nullopt;
    LimitSnapshot limit;
    limit.observed_ms = now_ms;
    limit.used_percent = std::clamp(*used, 0.0, 100.0);
    limit.window_minutes = kWeekMinutes;
    limit.resets_at_ms = reset_ms(window);
    return limit;
}

std::optional<LimitSnapshot> weekly_limit(yyjson_val* rate_limits, std::int64_t now_ms) {
    // The schema says to classify a row on its kind, never on its label.
    yyjson_val* limits = yyjson_obj_get(rate_limits, "limits");
    if (limits && yyjson_is_arr(limits)) {
        size_t index = 0, count = 0;
        yyjson_val* row = nullptr;
        yyjson_arr_foreach(limits, index, count, row) {
            if (!yyjson_is_obj(row)) continue;
            const char* kind = jstr(row, "kind");
            if (!kind || std::strcmp(kind, "weekly_all") != 0) continue;
            if (auto limit = window_limit(row, "percent_precise", "percent", now_ms)) return limit;
        }
    }
    return window_limit(yyjson_obj_get(rate_limits, "seven_day"), "utilization_precise", "utilization", now_ms);
}

}  // namespace

std::string claude_usage_request() {
    return std::string(
               "{\"type\":\"control_request\",\"request_id\":\"burndot-init\",\"request\":{\"subtype\":"
               "\"initialize\"}}\n"
               "{\"type\":\"control_request\",\"request_id\":\"") +
           kClaudeUsageRequestId + "\",\"request\":{\"subtype\":\"get_usage\",\"skip_behaviors\":true}}\n";
}

ClaudeUsageResult parse_claude_usage(std::string_view stdout_text, std::int64_t now_ms) {
    ClaudeUsageResult result;
    for_each_line(stdout_text, [&](int, std::string_view line) {
        if (result.outcome != ClaudeUsageOutcome::Pending) return;
        while (!line.empty() && json_space(line.front())) line.remove_prefix(1);
        if (line.empty() || line.front() != '{') return;
        YyDoc doc = parse_json(line);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) return;
        const char* type = jstr(root, "type");
        if (!type) return;
        // BurnDot sends no prompt, so a model reply means something is wrong: stop rather than spend.
        if (std::strcmp(type, "assistant") == 0 || std::strcmp(type, "result") == 0) {
            result.outcome = ClaudeUsageOutcome::ModelTurn;
            return;
        }
        if (std::strcmp(type, "control_response") != 0) return;
        yyjson_val* response = jobj(root, "response");
        const char* id = jstr(response, "request_id");
        if (!id || std::strcmp(id, kClaudeUsageRequestId) != 0) return;
        const char* subtype = jstr(response, "subtype");
        if (!subtype || std::strcmp(subtype, "success") != 0) {
            result.outcome = ClaudeUsageOutcome::Error;
            return;
        }
        yyjson_val* usage = jobj(response, "response");
        yyjson_val* rate_limits = jobj(usage, "rate_limits");
        yyjson_val* available = yyjson_obj_get(usage, "rate_limits_available");
        if (!rate_limits || !yyjson_is_obj(rate_limits) || (available && yyjson_is_false(available))) {
            result.outcome = ClaudeUsageOutcome::Unavailable;
            return;
        }
        result.outcome = ClaudeUsageOutcome::Ok;
        result.weekly = weekly_limit(rate_limits, now_ms);
    });
    return result;
}

}  // namespace burndot
