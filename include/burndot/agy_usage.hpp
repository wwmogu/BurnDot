#pragma once

// Antigravity's account quota from the official `agy usage --json` command (#234). BurnDot only runs
// agy, which signs in with its own stored login; BurnDot never reads agy's token or keyring. This
// file has the parts that need no process: reading agy's output and deciding when to run it again.

#include "burndot/record.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace burndot {

// The first agy with the `usage` subcommand. Older versions only had print-mode `/usage`, which before
// 1.1.11 spent a model turn, so BurnDot does not run them at all.
inline constexpr int kAgyUsageMajor = 1;
inline constexpr int kAgyUsageMinor = 5;
inline constexpr int kAgyUsagePatch = 22;

// True when `agy --version` output names a version at or above 1.5.22 (the first a.b.c in the text).
bool agy_version_supports_usage(std::string_view version_output);

enum class AgyUsageOutcome {
    Ok,          // A usage reply; weekly is the most used weekly bucket, or empty if there is none.
    SignIn,      // agy asked to sign in.
    ModelTurn,   // The reply shows a model turn or a conversation: stop, it may have cost quota.
    Error,       // agy answered with an error, or the output was not a usage reply.
};

struct AgyUsageResult {
    AgyUsageOutcome outcome = AgyUsageOutcome::Error;
    std::optional<LimitSnapshot> weekly;
};

// Reads agy's stdout (one JSON envelope per line, other lines ignored) and stderr. The envelope is
// {"status":"SUCCESS","command":{"name":"usage","data":{"groups":[{"name":..,"buckets":[{"id":..,
// "window":"weekly","remaining_fraction":0.66,"reset_time":"<RFC 3339>","disabled":false}]}]}}}.
// Of the enabled weekly buckets in every group, the one with the most used is kept, observed at now_ms.
AgyUsageResult parse_agy_usage(std::string_view stdout_text, std::string_view stderr_text, std::int64_t now_ms);

// When the window runs an agent's quota command again (agy here, and Codex's app-server). It never runs
// more often than every kQuotaAutoMinutes on its own, nor twice within kQuotaManualMinutes when the user
// presses Refresh. After a sign-in prompt, a model turn, a missing or too old tool, it stops until the
// user turns the setting off and on.
inline constexpr std::int64_t kQuotaAutoMinutes = 15;
inline constexpr std::int64_t kQuotaManualMinutes = 1;

struct QuotaProbeState {
    std::int64_t last_start_ms = 0;
    bool running = false;
    bool stopped = false;
};

bool quota_probe_due(const QuotaProbeState& state, std::int64_t now_ms, bool manual);

}  // namespace burndot
