// The steps of a scan that need no file system, threads or clock (see load_usage in src/load.cpp).

#include "burndot/discover.hpp"
#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"

#include "json_util.hpp"

#include <iterator>

namespace burndot {

ScanPlan plan_scan(const DiscoverResult& discovered, std::int64_t recent_cutoff_ms) {
    ScanPlan plan;
    ScanStats& scan = plan.scan;
    scan.home = discovered.home;
    scan.home_missing = discovered.home_missing;
    scan.searched = discovered.searched;
    scan.recent_cutoff_ms = recent_cutoff_ms;
    for (int i = 0; i < kSourceCount; ++i) {
        const Source source = static_cast<Source>(i);
        SourceScan& entry = scan.sources[i];
        entry.source = source;
        entry.discover_ms = discovered.discover_ms[i];
        entry.not_opened = discovered.not_opened[i];
        bool any = false;
        bool any_exists = false;
        int files = 0;
        for (const auto& dir : discovered.searched) {
            if (dir.source != source) continue;
            any = true;
            if (dir.exists) any_exists = true;
            files += dir.files;
        }
        if (files > 0)
            entry.note = SourceNote::None;
        else
            entry.note = any ? SourceNote::NoLogsFound : SourceNote::NoHome;
        if (!any)
            entry.status = SourceStatus::NoHome;
        else if (!any_exists)
            entry.status = SourceStatus::FolderMissing;
        else if (files == 0)
            entry.status = SourceStatus::NoLogs;
        else
            entry.status = SourceStatus::Ok;
    }
    for (int index = 0; index < static_cast<int>(discovered.files.size()); ++index) {
        const LogFile& file = discovered.files[static_cast<std::size_t>(index)];
        const int slot = static_cast<int>(file.source);
        SourceScan& entry = scan.sources[slot];
        ++entry.files;
        entry.bytes += file.size;
        const bool is_recent =
            recent_cutoff_ms <= 0 || file.mtime_unix_ms <= 0 || file.mtime_unix_ms >= recent_cutoff_ms;
        if (is_recent) {
            ++entry.recent_files;
            plan.recent[slot].push_back(index);
        } else {
            ++entry.deferred_files;
            plan.deferred[slot].push_back(index);
        }
    }
    return plan;
}

CacheUse plan_cache_use(const LogFile& log, bool cached, std::uintmax_t cached_size, std::int64_t cached_mtime_ns) {
    if (!cached) return CacheUse::Parse;
    if (cached_size == log.size && cached_mtime_ns == log.mtime_ns) return CacheUse::Reuse;
    const auto extension = log.path.extension();
    const bool compressed = extension == ".zst" || extension == ".ZST";
    if (source_spec(log.source).tail_reads && !compressed && log.size > cached_size && cached_size > 0)
        return CacheUse::Tail;
    return CacheUse::Parse;
}

std::vector<UsageRecord> dedup_sources(std::vector<std::vector<UsageRecord>> by_source,
                                       std::vector<Warning>& warnings) {
    by_source.resize(kSourceCount);
    std::vector<UsageRecord> out;
    for (const auto& spec : source_registry()) {
        auto rows = spec.dedup(std::move(by_source[static_cast<std::size_t>(source_index(spec.id))]), warnings);
        out.insert(out.end(), std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
    }
    return out;
}

void add_row_stats(ScanStats& scan, const std::vector<UsageRecord>& records) {
    for (const auto& record : records) {
        auto& entry = scan.sources[static_cast<int>(record.source)];
        ++entry.rows;
        std::int64_t row_tokens = 0;
        const bool row_ok =
            checked_add(row_tokens, record.input_tokens) && checked_add(row_tokens, record.output_tokens) &&
            checked_add(row_tokens, record.cache_creation_tokens) &&
            checked_add(row_tokens, record.cache_read_tokens) && checked_add(row_tokens, record.unexplained_tokens);
        if (!row_ok || !checked_add(entry.tokens, row_tokens)) {
            if (entry.note == SourceNote::None) entry.note = SourceNote::TokenOverflow;
        }
        if (record.timestamp_ms > entry.latest_ms) entry.latest_ms = record.timestamp_ms;
    }
}

}  // namespace burndot
