#include "burndot/agy_usage.hpp"

#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace burndot {

namespace {

constexpr std::int64_t kWeekMinutes = 7 * 24 * 60;

// The first "a.b.c" in text.
bool first_version(std::string_view text, int out[3]) {
    for (std::size_t start = 0; start < text.size(); ++start) {
        if (!std::isdigit(static_cast<unsigned char>(text[start]))) continue;
        if (start > 0 && std::isdigit(static_cast<unsigned char>(text[start - 1]))) continue;
        std::size_t at = start;
        int part = 0;
        bool ok = true;
        for (; part < 3; ++part) {
            if (at >= text.size() || !std::isdigit(static_cast<unsigned char>(text[at]))) {
                ok = false;
                break;
            }
            long value = 0;
            while (at < text.size() && std::isdigit(static_cast<unsigned char>(text[at])) && value < 100000)
                value = value * 10 + (text[at++] - '0');
            out[part] = static_cast<int>(value);
            if (part < 2) {
                if (at >= text.size() || text[at] != '.') {
                    ok = false;
                    break;
                }
                ++at;
            }
        }
        if (ok) return true;
    }
    return false;
}

bool model_turn(yyjson_val* root) {
    if (const auto turns = jint_key(root, "num_turns"); turns && *turns > 0) return true;
    const char* conversation = jstr(root, "conversation_id");
    return conversation && *conversation;
}

}  // namespace

bool agy_version_supports_usage(std::string_view version_output) {
    int v[3] = {};
    if (!first_version(version_output, v)) return false;
    const int need[3] = {kAgyUsageMajor, kAgyUsageMinor, kAgyUsagePatch};
    return std::lexicographical_compare(need, need + 3, v, v + 3) || std::equal(v, v + 3, need);
}

AgyUsageResult parse_agy_usage(std::string_view stdout_text, std::string_view stderr_text, std::int64_t now_ms) {
    AgyUsageResult result;
    bool replied = false;
    bool turned = false;
    for_each_line(stdout_text, [&](int, std::string_view line) {
        while (!line.empty() && json_space(line.front())) line.remove_prefix(1);
        if (line.empty() || line.front() != '{') return;
        YyDoc doc = parse_json(line);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) return;
        if (model_turn(root)) turned = true;
        const char* status = jstr(root, "status");
        yyjson_val* command = jobj(root, "command");
        const char* name = jstr(command, "name");
        yyjson_val* groups = jobj(jobj(command, "data"), "groups");
        if (!status || std::string_view(status) != "SUCCESS" || !name || std::string_view(name) != "usage" ||
            !groups || !yyjson_is_arr(groups))
            return;
        replied = true;
        std::size_t gi = 0, gmax = 0;
        yyjson_val* group = nullptr;
        yyjson_arr_foreach(groups, gi, gmax, group) {
            yyjson_val* buckets = jobj(group, "buckets");
            if (!buckets || !yyjson_is_arr(buckets)) continue;
            std::size_t bi = 0, bmax = 0;
            yyjson_val* bucket = nullptr;
            yyjson_arr_foreach(buckets, bi, bmax, bucket) {
                if (!yyjson_is_obj(bucket) || jbool(bucket, "disabled")) continue;
                const char* window = jstr(bucket, "window");
                if (!window || std::string_view(window) != "weekly") continue;
                const auto remaining = jreal_key(bucket, "remaining_fraction");
                if (!remaining || !std::isfinite(*remaining)) continue;
                LimitSnapshot limit;
                limit.observed_ms = now_ms;
                limit.used_percent = std::clamp((1.0 - *remaining) * 100.0, 0.0, 100.0);
                limit.window_minutes = kWeekMinutes;
                if (const char* reset = jstr(bucket, "reset_time")) {
                    std::int64_t ms = 0;
                    if (parse_timestamp_ms(reset, ms) && ms > 0) limit.resets_at_ms = ms;
                }
                if (!result.weekly || limit.used_percent > result.weekly->used_percent) result.weekly = limit;
            }
        }
    });
    if (turned) {
        result.outcome = AgyUsageOutcome::ModelTurn;
        result.weekly.reset();
    } else if (replied) {
        result.outcome = AgyUsageOutcome::Ok;
    } else if (stderr_text.find("Authentication required") != std::string_view::npos ||
               stdout_text.find("Authentication required") != std::string_view::npos) {
        result.outcome = AgyUsageOutcome::SignIn;
    }
    return result;
}

bool quota_probe_due(const QuotaProbeState& state, std::int64_t now_ms, bool manual) {
    if (state.running || state.stopped) return false;
    if (state.last_start_ms == 0) return true;
    const std::int64_t gap = (manual ? kQuotaManualMinutes : kQuotaAutoMinutes) * 60000;
    return now_ms - state.last_start_ms >= gap || now_ms < state.last_start_ms;
}

}  // namespace burndot
