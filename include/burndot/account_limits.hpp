#pragma once

// Weekly limits that an agent reports outside its usage logs (#232), kept in
// <data folder>/account-limits.json so the window and the command line both see them.

#include "burndot/record.hpp"
#include "burndot/source.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace burndot {

inline constexpr const char* kAccountLimitsFile = "account-limits.json";

// At most one weekly limit per source, indexed by source_index.
struct AccountLimits {
    std::optional<LimitSnapshot> weekly[kSourceCount];
};

// The weekly window from the JSON that Claude Code gives a status line command on stdin:
// rate_limits.seven_day with used_percentage (0 to 100) and resets_at (Unix seconds). The snapshot is
// observed at now_ms. None when the payload has no weekly window, as for API-key users or before
// the session's first response. A leading UTF-8 byte order mark is skipped.
std::optional<LimitSnapshot> statusline_weekly_limit(std::string_view json, std::int64_t now_ms);

// account-limits.json text and back. Unknown sources and malformed entries are skipped.
AccountLimits parse_account_limits(std::string_view text);
std::string account_limits_to_json(const AccountLimits& limits);

// True when `current` already holds the same percent and reset time as `candidate`; the time it was
// seen does not count.
bool same_limit(const std::optional<LimitSnapshot>& current, const LimitSnapshot& candidate);

// A saved limit with the same value is rewritten only when it was seen this long ago or more, so a
// status line that runs every few seconds writes at most every 5 minutes and "as of" stays that fresh.
inline constexpr std::int64_t kLimitRefreshMs = 5 * 60000;

// File IO (burndot_platform). An empty data_dir reads nothing and writes nothing.
AccountLimits read_account_limits(const std::filesystem::path& data_dir);
// Stores one source's weekly limit, keeping the others. Writes only when the value changed or the saved
// one was seen kLimitRefreshMs or more before; returns false with a reason when the write failed.
bool save_weekly_limit(const std::filesystem::path& data_dir, Source source, const LimitSnapshot& limit,
                       std::string& error);

}  // namespace burndot
