#pragma once

// Scanning: load_usage, its options and statistics, and the pure steps it is made of.

#include "burndot/discover.hpp"
#include "burndot/pricing.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"

#include <atomic>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

// Why a source has no rows, or that its token total overflowed. format_diagnose turns it into text,
// using the folders in ScanStats::searched.
enum class SourceNote { None, NoHome, NoLogsFound, TokenOverflow };

struct SourceScan {
    Source source = Source::Claude;
    int files = 0;
    int recent_files = 0;
    int deferred_files = 0;
    std::uint64_t bytes = 0;
    double discover_ms = 0;
    double parse_ms = 0;
    int rows = 0;
    std::int64_t tokens = 0;
    std::int64_t latest_ms = 0;
    int not_opened = 0;
    SourceStatus status = SourceStatus::NoLogs;
    SourceNote note = SourceNote::None;
};

struct FileProgress {
    int done = 0;
    int total = 0;
    int done_by_source[kSourceCount] = {};
    int total_by_source[kSourceCount] = {};
};

struct ScanStats {
    std::string home;
    bool home_missing = false;
    std::int64_t recent_cutoff_ms = 0;
    bool wrote_cache = false;
    // True when the scan threw. A single unreadable file is a warning, not this flag.
    bool failed = false;
    double total_ms = 0;
    SourceScan sources[kSourceCount];
    std::vector<SearchedDir> searched;
    // Models with tokens and no price, across every row, not only the open period.
    std::vector<std::string> unpriced_models;
    // The latest weekly-limit snapshot per source, indexed by source_index: Codex's from its logs, others
    // from <data folder>/account-limits.json (account_limits.hpp).
    std::optional<LimitSnapshot> weekly_limits[kSourceCount];
};

std::vector<std::string> collect_unpriced_models(const std::vector<UsageRecord>& records, const PriceTable& prices);

// A warning for an exception. A std::filesystem::filesystem_error names paths inside what(); they go to the
// warning's path field, which problem reports scrub as a known path, and the message keeps only the text
// before them (#225).
Warning exception_warning(const std::exception& ex, WarningKind kind);

inline void note_scan_exception(ScanStats& scan, std::vector<Warning>& warnings, const std::exception& ex) {
    warnings.push_back(exception_warning(ex, WarningKind::Failed));
    scan.failed = true;
}

inline void note_scan_exception(ScanStats& scan, std::vector<Warning>& warnings, std::string_view what) {
    Warning warning;
    warning.message = std::string(what);
    warning.kind = WarningKind::Failed;
    warnings.push_back(std::move(warning));
    scan.failed = true;
}

struct ScanUpdate {
    // True once every file new enough for the first paint has been parsed.
    bool recent_complete = false;
    bool done = false;
};

struct LoadOptions {
    DiscoverOptions discover;
    // Empty: do not read or write a cache, and do not read prices.json.
    std::filesystem::path data_dir;
    bool use_cache = true;
    // When false, an existing cache may be read and is never created or replaced.
    bool write_cache = true;
    // Files last modified before this instant are parsed after the recent batch.
    // 0 parses everything in one pass. The cache is still a full-file cache.
    std::int64_t recent_cutoff_ms = 0;
    // 0 selects a small pool (at most 4). 1 parses files one at a time.
    int parse_threads = 0;
    // Called from parser threads. Keep it short and do not wait on the scan.
    std::function<void(const FileProgress&)> on_progress;
    // Called from the scan thread after a source batch, never from the pool.
    std::function<void(const std::vector<UsageRecord>&, const PriceTable&, const ScanStats&, ScanUpdate)> on_snapshot;
    // Optional. Once it reads true the scan stops before the next file, writes no cache, and
    // returns with cancelled set. The flag must outlive the call.
    const std::atomic<bool>* cancel = nullptr;
};

struct LoadOutput {
    std::vector<UsageRecord> records;
    std::vector<Warning> warnings;
    PriceTable prices;
    bool used_price_file = false;
    ScanStats scan;
    // The scan was stopped through LoadOptions::cancel. records is empty and nothing was cached.
    bool cancelled = false;
};

LoadOutput load_usage(const LoadOptions& options);

// The steps of load_usage that need no file system, threads or clock. load_usage calls them in order.

// Per-source counts, status and note from discovery, and which files to parse first: files modified at
// or after recent_cutoff_ms (or all, when it is 0), by index into discovered.files, per source.
struct ScanPlan {
    ScanStats scan;
    std::vector<int> recent[kSourceCount];
    std::vector<int> deferred[kSourceCount];
};
ScanPlan plan_scan(const DiscoverResult& discovered, std::int64_t recent_cutoff_ms);

// What the usage cache can do for one discovered log, given its cached size and time (if any):
// reuse the cached rows, read only the bytes after cached_size (a grown log of a tail-read source,
// not compressed), or parse it whole.
enum class CacheUse { Parse, Reuse, Tail };
CacheUse plan_cache_use(const LogFile& log, bool cached, std::uintmax_t cached_size, std::int64_t cached_mtime_ns);

// Dates the rows of a source with ScanDating (#319) by what the last read of the same file found (before, the
// rows that read produced, from the usage cache) instead of putting all of a conversation's usage on its last
// update. Rows are matched by dedup_key, which names one running total (a thread, a session, a message):
// - unchanged totals keep the rows they had, with their dates;
// - totals that grew keep those rows and add one row with the growth, dated at the new row's time
//   (AtRowTime) or file_ms (AtFileTime), never before the rows it follows;
// - a total that went down (a thread reset, compacted or replaced) and a key not seen before are taken as
//   now has them, dated as the parser dated them.
// Keys gone from now are dropped. Without before (first read, no cache) the result is now.
std::vector<UsageRecord> date_by_scans(const std::vector<UsageRecord>& before, std::vector<UsageRecord> now,
                                       ScanDating dating, std::int64_t file_ms);

// What keep_one_copy compares for one copy of a running total: its latest row time and its tokens.
struct CopyTotals {
    std::int64_t latest_ms = 0;
    std::int64_t tokens = 0;
};
// True when candidate should replace kept.
using CopyPick = bool (*)(const CopyTotals& candidate, const CopyTotals& kept);

// For a source with ScanDating, whose running total can be several rows: when the same database is read from
// two roots, keeps for each dedup_key the rows of one copy, the one pick prefers over the copies before it, and
// drops the others. A copy is one file's rows: they must arrive together with sequence counting up from 0, as
// parse_log_file and load_usage give them. Other sources' rows pass through.
std::vector<UsageRecord> keep_one_copy(std::vector<UsageRecord> records, Source source, CopyPick pick);

// Dedups each source's rows (indexed by source) and joins them in registry order. Dedup warnings are
// appended to warnings.
std::vector<UsageRecord> dedup_sources(std::vector<std::vector<UsageRecord>> by_source, std::vector<Warning>& warnings);

// Adds rows, tokens and the latest time per source to scan. A source whose token total overflows
// gets the TokenOverflow note unless it already has one.
void add_row_stats(ScanStats& scan, const std::vector<UsageRecord>& records);

}  // namespace burndot
