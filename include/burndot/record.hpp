#pragma once

// Usage rows, warnings, and what parsing one log returns.

#include "burndot/source.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace burndot {

struct UsageRecord {
    Source source = Source::Claude;
    std::string session_id;
    std::string project;
    std::string model;
    std::int64_t timestamp_ms = 0;
    std::int64_t input_tokens = 0;
    std::int64_t output_tokens = 0;
    std::int64_t cache_creation_tokens = 0;
    std::int64_t cache_creation_1h_tokens = 0;  // subset of cache_creation_tokens
    std::int64_t cache_read_tokens = 0;
    std::int64_t reasoning_tokens = 0;  // subset of output_tokens; not billed again
    std::int64_t unexplained_tokens = 0;
    std::optional<double> stored_cost_usd;
    bool model_fallback = false;
    // Claude: message id, or message id + request id. Empty means "do not dedup".
    std::string dedup_key;
    std::string parent_session_id;
    // Codex prefix match: model + raw token tuple, no timestamp.
    std::string fingerprint;
    // Codex verbatim copy: timestamp + fingerprint.
    std::string verbatim_key;
    std::int64_t sequence = 0;
    // "", "standard", "flex", "fast", "ultrafast"
    std::string speed_tier;
    std::string turn_id;
    std::string source_path;
    // Empty, or the provider named on the request that produced this row.
    std::string route_provider;
};

std::int64_t classified_tokens(const UsageRecord& record);
std::int64_t total_tokens(const UsageRecord& record);
std::int64_t prompt_tokens(const UsageRecord& record);

// Skipped: a log or line was left out. Partial: a torn file kept a usable prefix.
// Failed: the scan itself threw. Cache: a cache read or write problem. Info: anything else.
enum class WarningKind { Skipped, Partial, Failed, Cache, Info };

// The code that creates a warning sets its kind; nothing reads the message text to decide behavior.
// There is no two-argument constructor, so {path, message} without a kind does not compile.
struct Warning {
    Warning() = default;
    Warning(std::string path_in, std::string message_in, WarningKind kind_in)
        : path(std::move(path_in)), message(std::move(message_in)), kind(kind_in) {}

    std::string path;
    std::string message;
    WarningKind kind = WarningKind::Info;
    Source source = Source::Claude;
    bool source_set = false;
};

enum class SourceStatus { NoHome, FolderMissing, NoLogs, Ok };

// One usage-limit window as an agent logged it, e.g. Codex's weekly limit. It is only as fresh as the
// log line it came from: observed_ms is that line's time, not the time of the scan.
struct LimitSnapshot {
    std::int64_t observed_ms = 0;
    double used_percent = 0;
    std::int64_t window_minutes = 0;
    // When the window starts over. 0 when the log did not say.
    std::int64_t resets_at_ms = 0;
};

// True when `candidate` was logged later than `current` (or there is no current one).
inline bool newer_limit(const std::optional<LimitSnapshot>& current, const LimitSnapshot& candidate) {
    return !current || candidate.observed_ms >= current->observed_ms;
}

struct ParseResult {
    std::vector<UsageRecord> records;
    std::vector<Warning> warnings;
    // A tail read did not land on a line boundary. The caller should parse the whole file.
    bool rejected_tail = false;
    // The file could not be read or decompressed, so nothing was parsed. The result says nothing
    // about the file's contents and must not be cached as if the file had been read.
    bool unread = false;
    // Codex: the latest weekly-limit snapshot in this log, if any.
    std::optional<LimitSnapshot> weekly_limit;
};

}  // namespace burndot
