#include "burndot/codex_rpc.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace burndot {

namespace {

constexpr std::int64_t kWeekMinutes = 7 * 24 * 60;
constexpr std::int64_t kLargestSeconds = 100000000000;  // year 5138

std::string json_string(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out.push_back('\\');
        if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
    }
    out.push_back('"');
    return out;
}

}  // namespace

std::string codex_rate_limit_request(std::string_view client_version) {
    return "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"clientInfo\":{\"name\":\"burndot\","
           "\"version\":" +
           json_string(client_version) +
           "}}}\n"
           "{\"jsonrpc\":\"2.0\",\"method\":\"initialized\",\"params\":{}}\n"
           "{\"jsonrpc\":\"2.0\",\"id\":" +
           std::to_string(kCodexRateLimitsId) + ",\"method\":\"account/rateLimits/read\",\"params\":{}}\n";
}

CodexRpcResult parse_codex_rate_limits(std::string_view stdout_text, std::int64_t now_ms) {
    CodexRpcResult result;
    for_each_line(stdout_text, [&](int, std::string_view line) {
        if (result.outcome != CodexRpcOutcome::Pending) return;
        while (!line.empty() && json_space(line.front())) line.remove_prefix(1);
        if (line.empty() || line.front() != '{') return;
        YyDoc doc = parse_json(line);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) return;
        const auto id = jint_key(root, "id");
        if (!id || *id != kCodexRateLimitsId) return;
        if (yyjson_val* error = jobj(root, "error"); error && !yyjson_is_null(error)) {
            result.outcome = CodexRpcOutcome::Error;
            return;
        }
        yyjson_val* limits = jobj(jobj(root, "result"), "rateLimits");
        result.outcome = CodexRpcOutcome::Ok;
        if (!limits || !yyjson_is_obj(limits)) return;
        for (const char* name : {"primary", "secondary"}) {
            yyjson_val* window = jobj(limits, name);
            if (!window || !yyjson_is_obj(window)) continue;
            const auto minutes = jint_key(window, "windowDurationMins");
            if (!minutes || std::llabs(*minutes - kWeekMinutes) > 1) continue;
            const auto used = jreal_key(window, "usedPercent");
            if (!used || !std::isfinite(*used)) continue;
            LimitSnapshot limit;
            limit.observed_ms = now_ms;
            limit.used_percent = std::clamp(*used, 0.0, 100.0);
            limit.window_minutes = kWeekMinutes;
            if (const auto at = jint_key(window, "resetsAt"); at && *at > 0)
                limit.resets_at_ms = *at < kLargestSeconds ? *at * 1000 : *at;
            result.weekly = limit;
        }
    });
    return result;
}

}  // namespace burndot
