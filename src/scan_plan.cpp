// The steps of a scan that need no file system, threads or clock (see load_usage in src/load.cpp).

#include "burndot/discover.hpp"
#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <unordered_map>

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

namespace {

// The counts a running total is made of. The 1-hour cache writes and reasoning are subsets of the cache writes
// and the output, and grow with them.
constexpr std::int64_t UsageRecord::* kCounts[] = {&UsageRecord::input_tokens,
                                                   &UsageRecord::output_tokens,
                                                   &UsageRecord::cache_creation_tokens,
                                                   &UsageRecord::cache_creation_1h_tokens,
                                                   &UsageRecord::cache_read_tokens,
                                                   &UsageRecord::reasoning_tokens,
                                                   &UsageRecord::unexplained_tokens};

// A row's tokens, the subsets left out; saturates instead of overflowing.
std::int64_t row_tokens(const UsageRecord& record) {
    std::int64_t sum = 0;
    for (const auto count : kCounts) {
        if (count == &UsageRecord::cache_creation_1h_tokens || count == &UsageRecord::reasoning_tokens) continue;
        if (!checked_add(sum, record.*count)) return std::numeric_limits<std::int64_t>::max();
    }
    return sum;
}

}  // namespace

std::vector<UsageRecord> date_by_scans(const std::vector<UsageRecord>& before, std::vector<UsageRecord> now,
                                       ScanDating dating, std::int64_t file_ms) {
    if (dating == ScanDating::None || before.empty()) return now;
    // The rows the last read left for each running total, and their sum.
    struct Earlier {
        std::vector<const UsageRecord*> rows;
        UsageRecord total;
        bool summed = true;
        bool used = false;
    };
    std::unordered_map<std::string, Earlier> earlier;
    for (const auto& record : before) {
        if (record.dedup_key.empty()) continue;
        Earlier& entry = earlier[record.dedup_key];
        entry.rows.push_back(&record);
        for (const auto count : kCounts) entry.summed = entry.summed && checked_add(entry.total.*count, record.*count);
        if (record.stored_cost_usd)
            entry.total.stored_cost_usd = entry.total.stored_cost_usd.value_or(0) + *record.stored_cost_usd;
        entry.total.timestamp_ms = std::max(entry.total.timestamp_ms, record.timestamp_ms);
    }
    std::vector<UsageRecord> out;
    out.reserve(now.size());
    for (auto& record : now) {
        const auto found = record.dedup_key.empty() ? earlier.end() : earlier.find(record.dedup_key);
        if (found == earlier.end() || !found->second.summed || found->second.used) {
            out.push_back(std::move(record));
            continue;
        }
        Earlier& entry = found->second;
        entry.used = true;
        bool same = true;
        bool grew = true;
        for (const auto count : kCounts) {
            same = same && record.*count == entry.total.*count;
            grew = grew && record.*count >= entry.total.*count;
        }
        if (!grew) {
            out.push_back(std::move(record));
            continue;
        }
        for (const UsageRecord* row : entry.rows) out.push_back(*row);
        if (same) continue;
        UsageRecord growth = std::move(record);
        for (const auto count : kCounts) growth.*count -= entry.total.*count;
        if (growth.stored_cost_usd)
            growth.stored_cost_usd = std::max(0.0, *growth.stored_cost_usd - entry.total.stored_cost_usd.value_or(0));
        const std::int64_t at = dating == ScanDating::AtFileTime ? file_ms : growth.timestamp_ms;
        growth.timestamp_ms = std::max(at, entry.total.timestamp_ms);
        out.push_back(std::move(growth));
    }
    for (std::size_t i = 0; i < out.size(); ++i) out[i].sequence = static_cast<std::int64_t>(i);
    return out;
}

std::vector<UsageRecord> keep_one_copy(std::vector<UsageRecord> records, Source source, CopyPick pick) {
    // A copy is one file's rows. Each file's rows arrive together, numbered from 0 (sequence), so a new copy
    // starts where the path changes or the numbering starts again (the same file listed twice).
    std::vector<int> copy_of(records.size(), -1);
    int copies = -1;
    const UsageRecord* previous = nullptr;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const UsageRecord& record = records[i];
        if (record.source != source) continue;
        if (!previous || previous->source_path != record.source_path || record.sequence <= previous->sequence)
            ++copies;
        copy_of[i] = copies;
        previous = &record;
    }
    // For each key, its copies in the order first seen, with their totals; then the copy pick settles on.
    struct Copies {
        std::vector<std::pair<int, CopyTotals>> copies;
        int kept = -1;
    };
    std::unordered_map<std::string, Copies> keys;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const UsageRecord& record = records[i];
        if (copy_of[i] < 0 || record.dedup_key.empty()) continue;
        auto& list = keys[record.dedup_key].copies;
        auto copy =
            std::find_if(list.begin(), list.end(), [&](const auto& entry) { return entry.first == copy_of[i]; });
        if (copy == list.end()) copy = list.insert(list.end(), {copy_of[i], CopyTotals{}});
        copy->second.latest_ms = std::max(copy->second.latest_ms, record.timestamp_ms);
        if (!checked_add(copy->second.tokens, row_tokens(record)))
            copy->second.tokens = std::numeric_limits<std::int64_t>::max();
    }
    for (auto& item : keys) {
        Copies& entry = item.second;
        const CopyTotals* best = &entry.copies.front().second;
        entry.kept = entry.copies.front().first;
        for (std::size_t i = 1; i < entry.copies.size(); ++i) {
            if (pick(entry.copies[i].second, *best)) {
                best = &entry.copies[i].second;
                entry.kept = entry.copies[i].first;
            }
        }
    }
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (std::size_t i = 0; i < records.size(); ++i) {
        if (copy_of[i] >= 0 && !records[i].dedup_key.empty() && keys[records[i].dedup_key].kept != copy_of[i])
            continue;
        kept.push_back(std::move(records[i]));
    }
    return kept;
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
