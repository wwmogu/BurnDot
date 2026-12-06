#pragma once

// Claude's weekly limit read live from the user's own Claude Code (#322), so that no status line has to
// be given up for it. BurnDot starts `claude -p` in stream-json mode and sends two control requests,
// initialize and get_usage; it never sends a prompt, so no model turn runs. Claude Code signs in with its
// own login; BurnDot never opens its credentials. This file has the parts that need no process: the lines
// BurnDot writes and reading the reply.

#include "burndot/record.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace burndot {

// The request_id of the get_usage request in claude_usage_request().
inline constexpr const char* kClaudeUsageRequestId = "burndot-usage";

// The arguments after `claude`: print mode with stream-json in and out, no transcript written, no MCP
// servers started, and only project settings (from the data folder it runs in), so the user's own
// SessionStart hooks do not run on every read.
inline constexpr const wchar_t* kClaudeUsageArguments =
    L"-p --input-format stream-json --output-format stream-json --verbose --no-session-persistence "
    L"--strict-mcp-config --setting-sources project";

// Two control requests for stdin, newline-terminated: initialize, then get_usage with skip_behaviors
// (only the plan limits, no scan of local transcripts). Nothing else is ever sent.
std::string claude_usage_request();

enum class ClaudeUsageOutcome {
    Pending,      // no answer to get_usage yet
    Ok,           // an answer; weekly is set when it had a weekly window
    Unavailable,  // plan limits do not apply: an API key, Bedrock or Vertex, or signed out
    Error,        // Claude Code refused the request, e.g. a version without get_usage
    ModelTurn,    // a model reply showed up; BurnDot stops asking
};

struct ClaudeUsageResult {
    ClaudeUsageOutcome outcome = ClaudeUsageOutcome::Pending;
    std::optional<LimitSnapshot> weekly;
};

// Reads Claude Code's stdout so far, one JSON message per line. The answer is
// {"type":"control_response","response":{"subtype":"success","request_id":"burndot-usage","response":{...}}}
// whose response has rate_limits_available and rate_limits. The weekly limit is the rate_limits.limits
// entry of kind "weekly_all" (percent_precise or percent, resets_at as ISO 8601), else
// rate_limits.seven_day (utilization_precise or utilization, resets_at), observed at now_ms.
ClaudeUsageResult parse_claude_usage(std::string_view stdout_text, std::int64_t now_ms);

}  // namespace burndot
