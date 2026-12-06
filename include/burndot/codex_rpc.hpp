#pragma once

// Codex's weekly limit read live from the official `codex app-server` (#235). Codex signs in with its own
// stored login; BurnDot never opens auth.json. This file has the parts that need no process: the lines
// BurnDot writes to the app-server and reading its reply.

#include "burndot/record.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace burndot {

// The id of the account/rateLimits/read request in codex_rate_limit_request().
inline constexpr int kCodexRateLimitsId = 2;

// JSON-RPC lines for stdin, newline-terminated: initialize (id 1), the initialized notification, then
// account/rateLimits/read (id 2). Nothing else is ever sent.
std::string codex_rate_limit_request(std::string_view client_version);

enum class CodexRpcOutcome {
    Pending,  // no reply to the request yet
    Ok,       // a reply; weekly is set when it had a weekly window
    Error,    // the app-server answered the request with an error (signed out, API key, ...)
};

struct CodexRpcResult {
    CodexRpcOutcome outcome = CodexRpcOutcome::Pending;
    std::optional<LimitSnapshot> weekly;
};

// Reads the app-server's stdout so far, one JSON message per line. The reply to id 2 is
// {"id":2,"result":{"rateLimits":{"primary":{...},"secondary":{...}}}} where each window has usedPercent,
// windowDurationMins and resetsAt (Unix seconds). The window whose length is a week (to within a minute)
// is the weekly one, observed at now_ms.
CodexRpcResult parse_codex_rate_limits(std::string_view stdout_text, std::int64_t now_ms);

}  // namespace burndot
