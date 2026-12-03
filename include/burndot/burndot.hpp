#pragma once

// Public API of the BurnDot core. The Windows UI is not part of this header.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

inline constexpr int kSchemaVersion = 1;
inline constexpr const char* kVersion = "0.5.1";
// Opened in the browser only after the user reviews a report. The program does not post it.
// No GitHub repository was named for this project, so this is the single place to change.
inline constexpr const char* kReportIssueUrl = "https://github.com/wwmogu/BurnDot/issues/new";
inline constexpr int kGithubUrlLimit = 7500;

// Stable order. Mask bit 1 << index is what settings.json has stored since 0.2.2
// for Claude, Codex, and Grok. Pi and DeepSeek Harness use the next bits.
enum class Source { Claude = 0, Codex = 1, Grok = 2, Pi = 3, Dsh = 4 };
inline constexpr int kSourceCount = 5;
inline constexpr int kAllSourceMask = (1 << kSourceCount) - 1;

// Logged: auto and display use a cost recorded in the log. Table: the price snapshot.
// DeepSeek: the dated peak/off-peak table, never a cost from the log.
enum class SourceCost { Logged, Table, DeepSeek };

struct LogFile;
struct ParseResult;
struct UsageRecord;
struct Warning;

// Parses one log's text. file carries the project and session id found by discovery; path is the
// path shown in warnings and stored on each row.
using SourceParseFn = ParseResult (*)(std::string_view text, const LogFile& file, std::string path);
// Removes rows that one source writes more than once. May add warnings.
using SourceDedupFn = std::vector<UsageRecord> (*)(std::vector<UsageRecord> records, std::vector<Warning>& warnings);

struct SourceSpec {
    Source id = Source::Claude;
    const char* key = "";
    const char* label_key = "";
    int mask_bit = 0;
    SourceCost cost = SourceCost::Table;
    // Environment variables consulted for the default directory, highest priority first.
    const char* env0 = "";
    const char* env1 = "";
    const char* env2 = "";
    SourceParseFn parse = nullptr;
    SourceDedupFn dedup = nullptr;
    // True when every row is self-contained, so a grown log can be read from where the cache stopped.
    // Pi and DeepSeek Harness carry session state on earlier lines and are always read whole.
    bool tail_reads = false;
};

std::span<const SourceSpec> source_registry();
const SourceSpec& source_spec(Source source);
int source_index(Source source);

const char* source_name(Source source);
bool source_from_name(std::string_view name, Source& out);

enum class CostMode { Auto, Calculate, Display };

bool cost_mode_from_name(std::string_view name, CostMode& out);
const char* cost_mode_name(CostMode mode);

// Codex service-tier override. Auto uses the tier recorded on each event.
enum class SpeedTier { Auto, Standard, Flex, Fast, Ultrafast };

bool speed_from_name(std::string_view name, SpeedTier& out);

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

struct ParseResult {
    std::vector<UsageRecord> records;
    std::vector<Warning> warnings;
    // A tail read did not land on a line boundary. The caller should parse the whole file.
    bool rejected_tail = false;
    // The file could not be read or decompressed, so nothing was parsed. The result says nothing
    // about the file's contents and must not be cached as if the file had been read.
    bool unread = false;
};

bool parse_timestamp_ms(std::string_view text, std::int64_t& epoch_ms);

struct CivilDate {
    int year = 1970;
    int month = 1;
    int day = 1;
    bool operator==(const CivilDate& other) const {
        return year == other.year && month == other.month && day == other.day;
    }
    bool operator<(const CivilDate& other) const {
        if (year != other.year) return year < other.year;
        if (month != other.month) return month < other.month;
        return day < other.day;
    }
};

std::string format_date(CivilDate date);
std::string format_month(CivilDate date);
std::string format_rfc3339_utc(std::int64_t epoch_ms);
CivilDate add_days(CivilDate date, int days);
// 0 = Monday ... 6 = Sunday.
int weekday_monday0(CivilDate date);
bool parse_week_start(std::string_view name, int& monday0);
const char* week_start_name(int monday0);

// UTC, "local", a built-in IANA name, or a fixed offset such as UTC+8.
class TimeZone {
public:
    static bool parse(std::string_view name, TimeZone& out, std::string& error);
    CivilDate to_local_date(std::int64_t epoch_ms) const;
    // Seconds east of UTC. Local time uses the C library; an unknown zone is not constructed.
    int offset_seconds(std::int64_t epoch_ms) const;
    const std::string& name() const { return name_; }

private:
    enum class Kind { Utc, Local, Fixed, Rules };
    Kind kind_ = Kind::Utc;
    int fixed_offset_sec_ = 0;
    int rule_id_ = -1;
    std::string name_;
};

struct DiscoverOptions {
    std::filesystem::path home;
    // Values of each source's environment variables, indexed by source and then by the row's
    // env0, env1, env2 (see SourceSpec). Empty means unset. read_source_env fills them.
    // Pi: the session dir (env0) wins, then the agent dir (env1) plus "/sessions", then env2 the same way.
    // DeepSeek Harness: comma-separated; empty or whitespace means unset.
    std::string env[kSourceCount][3];
    // When non-empty, these replace environment and home discovery for that source.
    std::vector<std::filesystem::path> roots[kSourceCount];
    // Sources to leave out.
    bool skip[kSourceCount] = {};
    // Called on the discover thread. The view is valid only for that call.
    std::function<void(std::string_view)> on_status;

    std::vector<std::filesystem::path>& roots_of(Source source) { return roots[static_cast<int>(source)]; }
    const std::vector<std::filesystem::path>& roots_of(Source source) const { return roots[static_cast<int>(source)]; }
    std::string& env_of(Source source, int slot) { return env[static_cast<int>(source)][slot]; }
    const std::string& env_of(Source source, int slot) const { return env[static_cast<int>(source)][slot]; }
    bool loads(Source source) const { return !skip[static_cast<int>(source)]; }
    void set_loaded(Source source, bool on) { skip[static_cast<int>(source)] = !on; }
};

// Fills options.env from each registry row's variable names; get reads one variable (empty if unset).
void read_source_env(DiscoverOptions& options, const std::function<std::string(const char*)>& get);

struct LogFile {
    std::filesystem::path path;
    std::string project;
    std::string session_id;
    Source source = Source::Claude;
    std::uintmax_t size = 0;
    std::int64_t mtime_ns = 0;
    std::int64_t mtime_unix_ms = 0;
};

struct SearchedDir {
    Source source = Source::Claude;
    std::string path;
    bool exists = false;
    int files = 0;
};

struct DiscoverResult {
    std::vector<LogFile> files;
    std::vector<Warning> warnings;
    std::vector<SearchedDir> searched;
    std::string home;
    bool home_missing = false;
    double discover_ms[kSourceCount] = {};
    // Log-like files or empty session folders that were listed and not read.
    int not_opened[kSourceCount] = {};
};

// Counts entries walked during discovery and reports every 128th through status as "<label> <count>".
struct WalkTick {
    int seen = 0;
    const std::function<void(std::string_view)>* status = nullptr;
    const char* label = "";
};

// What one source's discover function works with. It appends to result.files, result.warnings and
// result.not_opened[its source], and calls searched(shown folder, result.files.size() before that
// folder) once for each root it looked at, found or not.
struct SourceDiscovery {
    const DiscoverOptions& options;
    DiscoverResult& result;
    WalkTick* tick = nullptr;
    std::function<void(const std::filesystem::path& shown, int files_before)> searched;
};

// Finds one source's roots (DiscoverOptions roots, then its environment variables, then the defaults
// under home) and adds the log files under them.
using SourceDiscoverFn = void (*)(SourceDiscovery& discovery);
// The discover function of a source. Discovery walks folders, so it lives with the file IO
// (src/files.cpp), not in the core registry; every registry source has one.
SourceDiscoverFn discover_function(Source source);

// Runs each loaded source's discover function in registry order, then sorts the files by path.
DiscoverResult discover_logs(const DiscoverOptions& options);
void discover_claude_logs(SourceDiscovery& discovery);
void discover_codex_logs(SourceDiscovery& discovery);
void discover_grok_logs(SourceDiscovery& discovery);
void discover_pi_logs(SourceDiscovery& discovery);
void discover_dsh_logs(SourceDiscovery& discovery);

ParseResult parse_claude_jsonl(std::string_view text, std::string project, std::string path, std::int64_t fallback_ms);
ParseResult parse_codex_jsonl(std::string_view text, std::string path, std::int64_t fallback_ms);
ParseResult parse_grok_jsonl(std::string_view text, std::string session_id, std::string path, std::int64_t fallback_ms);
ParseResult parse_pi_jsonl(std::string_view text, std::string project, std::string path, std::int64_t fallback_ms);
ParseResult parse_dsh_jsonl(std::string_view text, std::string project, std::string session_id, std::string path,
                            std::int64_t fallback_ms);
std::vector<UsageRecord> dedup_pi(std::vector<UsageRecord> records);
// Same dedup key: keep the copy with more billable tokens, then more output tokens.
std::vector<UsageRecord> dedup_dsh(std::vector<UsageRecord> records);

struct ZstdResult {
    std::string text;
    bool ok = false;
    // Compressed bytes left unread after a complete prefix. Zero when ok and the frame was whole.
    std::uint64_t dropped_bytes = 0;
    std::string error;
};
// A torn frame after at least one decoded byte keeps that prefix and sets dropped_bytes.
// A buffer that never yields a byte fails with ok == false.
ZstdResult decompress_zstd(std::string_view compressed);

// True during DeepSeek peak: Mon-Fri 01:00-04:00 and 06:00-10:00 UTC, ends exclusive.
// exclude_cn_holidays uses the State Council holiday notices in src/cn_holidays.inc (generated by
// scripts/refresh_holidays.py). Holiday and make-up dates are China civil dates (UTC+8), which match the
// UTC date during peak hours.
bool deepseek_is_peak(std::int64_t epoch_ms, bool exclude_cn_holidays);
// Last calendar year the built-in Chinese holiday table covers.
int cn_holiday_last_year();

// Sorted IANA names from the shipped tz database, not including "UTC" or "local".
std::span<const std::string> iana_zone_names();
// offset 0 reads the whole file. A positive offset reads only the appended tail
// and sets rejected_tail when that offset is not a line boundary.
ParseResult parse_log_file(const LogFile& file, std::uintmax_t offset = 0);

std::vector<UsageRecord> dedup_claude(std::vector<UsageRecord> records);
std::vector<UsageRecord> dedup_codex(std::vector<UsageRecord> records, std::vector<Warning>& warnings);
std::vector<UsageRecord> dedup_grok(std::vector<UsageRecord> records);

class PriceTable {
public:
    PriceTable();
    ~PriceTable();
    PriceTable(PriceTable&&) noexcept;
    PriceTable& operator=(PriceTable&&) noexcept;
    PriceTable(const PriceTable&) = delete;
    PriceTable& operator=(const PriceTable&) = delete;

    bool load_json(std::string_view json, std::string& error);
    bool load_embedded();
    bool load_file(const std::filesystem::path& path, std::string& error);
    std::size_t size() const;

    struct Quote {
        bool found = false;
        double usd = 0;
        bool estimated = false;
    };

    // tier is "standard", "flex", "fast", or "ultrafast".
    // exclude_cn_holidays applies only to a DeepSeek model priced by the peak table.
    Quote cost_for(const UsageRecord& record, std::string_view tier, bool exclude_cn_holidays = false) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct ReportOptions {
    CostMode mode = CostMode::Auto;
    SpeedTier speed = SpeedTier::Auto;
    std::string timezone = "local";
    std::string start_of_week = "monday";
    std::optional<int> since_yyyymmdd;
    std::optional<int> until_yyyymmdd;
    bool include_cost = true;
    bool by_agent = false;
    // Step 2 of DeepSeek peak pricing. Off by default, so holidays stay at the peak rate.
    bool exclude_cn_holidays = false;
    // "all", "daily", "weekly", "monthly", or "session".
    std::string section = "all";
    std::string language = "en";
};

struct ModelBreakdown {
    std::string model_name;
    std::int64_t input_tokens = 0;
    std::int64_t output_tokens = 0;
    std::int64_t cache_creation_tokens = 0;
    std::int64_t cache_creation_1h_tokens = 0;
    std::int64_t cache_read_tokens = 0;
    std::int64_t unexplained_tokens = 0;
    double cost = 0;
    double stored_cost = 0;
    bool has_stored_cost = false;
    bool missing_pricing = false;
    bool estimated_pricing = false;
    bool is_fallback = false;
};

struct AgentUsage {
    Source source = Source::Claude;
    std::int64_t input_tokens = 0;
    std::int64_t output_tokens = 0;
    std::int64_t cache_creation_tokens = 0;
    std::int64_t cache_read_tokens = 0;
    std::int64_t unexplained_tokens = 0;
    std::int64_t total_tokens = 0;
    double cost = 0;
    std::vector<std::string> models_used;
    std::vector<ModelBreakdown> model_breakdowns;
};

struct PeriodRow {
    std::string period;
    Source source = Source::Claude;  // meaningful for session rows
    bool mixed_sources = true;
    std::string project;
    std::int64_t first_activity_ms = 0;
    std::int64_t last_activity_ms = 0;
    std::vector<AgentUsage> agents;
    AgentUsage total;
};

struct Report {
    std::vector<PeriodRow> daily;
    std::vector<PeriodRow> weekly;
    std::vector<PeriodRow> monthly;
    std::vector<PeriodRow> sessions;
    AgentUsage totals;
    std::vector<std::string> unpriced_models;
    std::vector<std::string> estimated_models;
    std::vector<std::string> notes;
    std::string timezone;
    CostMode mode = CostMode::Auto;
    std::string start_of_week = "monday";
    std::string error;
};

struct SummaryBucket {
    std::string period;
    AgentUsage total;
    std::vector<AgentUsage> agents;
};

struct DayPoint {
    std::string date;
    double cost = 0;
    std::int64_t tokens = 0;
};

struct Summary {
    SummaryBucket today;
    SummaryBucket week;
    SummaryBucket month;
    // Rolling windows ending today, inclusive. Independent of the calendar week.
    SummaryBucket days7;
    SummaryBucket days30;
    // Fourteen days ending today, oldest first. Missing days are zeros.
    std::vector<DayPoint> recent_days;
    // Every local day that had usage, used to build other ranges.
    std::vector<PeriodRow> daily;
    // Local date of the "now" used to build the calendar buckets.
    CivilDate anchor;
    std::vector<std::string> unpriced_models;
    std::vector<std::string> notes;
    std::string error;
};

enum class PanelPeriod { Today, ThisWeek, ThisMonth, Yesterday, Last7, Last30, ThisYear, All, Custom };

struct DateSpan {
    bool unbounded = false;
    int from_yyyymmdd = 0;
    int until_yyyymmdd = 0;
};

inline int yyyymmdd(CivilDate date) { return date.year * 10000 + date.month * 100 + date.day; }

inline bool parse_ymd(std::string_view text, int& ymd) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') return false;
    int year = 0;
    int month = 0;
    int day = 0;
    for (int i = 0; i < 4; ++i) {
        if (text[static_cast<std::size_t>(i)] < '0' || text[static_cast<std::size_t>(i)] > '9') return false;
        year = year * 10 + (text[static_cast<std::size_t>(i)] - '0');
    }
    for (int i = 5; i < 7; ++i) {
        if (text[static_cast<std::size_t>(i)] < '0' || text[static_cast<std::size_t>(i)] > '9') return false;
        month = month * 10 + (text[static_cast<std::size_t>(i)] - '0');
    }
    for (int i = 8; i < 10; ++i) {
        if (text[static_cast<std::size_t>(i)] < '0' || text[static_cast<std::size_t>(i)] > '9') return false;
        day = day * 10 + (text[static_cast<std::size_t>(i)] - '0');
    }
    if (month < 1 || month > 12 || day < 1 || day > 31) return false;
    ymd = year * 10000 + month * 100 + day;
    return true;
}

// Calendar tabs are Today / This week / This month. The other values are the extra menu.
// week_start is 0 for Monday through 6 for Sunday. Custom dates are inclusive and swapped if reversed.
inline DateSpan period_span(PanelPeriod period, CivilDate today, int week_start, int custom_from, int custom_until) {
    if (week_start < 0) week_start = 0;
    if (week_start > 6) week_start = 6;
    const int today_key = yyyymmdd(today);
    switch (period) {
        case PanelPeriod::Today:
            return {false, today_key, today_key};
        case PanelPeriod::Yesterday: {
            const int key = yyyymmdd(add_days(today, -1));
            return {false, key, key};
        }
        case PanelPeriod::ThisWeek: {
            const int delta = (weekday_monday0(today) - week_start + 7) % 7;
            const CivilDate start = add_days(today, -delta);
            return {false, yyyymmdd(start), yyyymmdd(add_days(start, 6))};
        }
        case PanelPeriod::ThisMonth: {
            CivilDate next{today.year, today.month + 1, 1};
            if (next.month == 13) {
                next.month = 1;
                next.year += 1;
            }
            return {false, yyyymmdd(CivilDate{today.year, today.month, 1}), yyyymmdd(add_days(next, -1))};
        }
        case PanelPeriod::Last7:
            return {false, yyyymmdd(add_days(today, -6)), today_key};
        case PanelPeriod::Last30:
            return {false, yyyymmdd(add_days(today, -29)), today_key};
        case PanelPeriod::ThisYear:
            return {false, today.year * 10000 + 101, today.year * 10000 + 1231};
        case PanelPeriod::All:
            return {true, 0, 0};
        case PanelPeriod::Custom: {
            int from = custom_from;
            int until = custom_until;
            if (from > until) std::swap(from, until);
            return {false, from, until};
        }
    }
    return {false, today_key, today_key};
}

enum class BallFace { TodayCost, TodayTokens, WeekCost };

inline BallFace ball_face_from_name(std::string_view name) {
    if (name == "todayTokens") return BallFace::TodayTokens;
    if (name == "weekCost") return BallFace::WeekCost;
    return BallFace::TodayCost;
}

inline const char* ball_face_name(BallFace face) {
    switch (face) {
        case BallFace::TodayTokens:
            return "todayTokens";
        case BallFace::WeekCost:
            return "weekCost";
        case BallFace::TodayCost:
            break;
    }
    return "todayCost";
}

struct BallReadout {
    bool show_tokens = false;
    std::int64_t tokens = 0;
    double cost = 0;
    // Models that contributed tokens but had no price. Shown instead of a silent $0.
    std::string unpriced;
};

// source_mask bits: 1 Claude, 2 Codex, 4 Grok. The panel is unaffected.
inline BallReadout ball_readout(BallFace face, int source_mask, const SummaryBucket& today, const SummaryBucket& week) {
    BallReadout readout;
    const SummaryBucket& bucket = face == BallFace::WeekCost ? week : today;
    readout.show_tokens = face == BallFace::TodayTokens;
    for (const auto& agent : bucket.agents) {
        const int bit = 1 << static_cast<int>(agent.source);
        if ((source_mask & bit) == 0) continue;
        readout.tokens += agent.total_tokens;
        readout.cost += agent.cost;
        for (const auto& model : agent.model_breakdowns) {
            if (!model.missing_pricing || model.model_name.empty()) continue;
            if (!readout.unpriced.empty()) readout.unpriced += ", ";
            readout.unpriced += model.model_name;
        }
    }
    return readout;
}

// burndot.exe is the Windows GUI program and only opens the ball.
// Any extra argument is a command. That executable does not run commands.
inline bool gui_exe_has_cli_args(int argc) { return argc > 1; }

// One line, CRLF, no dialog. The console program is burndot-cli.exe.
inline constexpr const char* kGuiCliHint =
    "burndot.exe is the floating window. Run burndot-cli.exe for --help, --version, --diagnose, and other "
    "commands.\r\n";

struct IssueLink {
    bool prefilled = false;
    std::string url;
};

Report build_report(const std::vector<UsageRecord>& records, const PriceTable& prices, const ReportOptions& options);
Summary summarize_current(const std::vector<UsageRecord>& records, const PriceTable& prices,
                          const ReportOptions& options, std::int64_t now_ms);
SummaryBucket summarize_span(const std::vector<PeriodRow>& daily, DateSpan span);

// schemaVersion 1. section controls which period arrays are emitted.
std::string report_to_json(const Report& report, const Summary* summary, const ReportOptions& options);
std::string report_to_text(const Summary& summary, const Report& report, std::string_view language);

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
};

std::vector<std::string> collect_unpriced_models(const std::vector<UsageRecord>& records, const PriceTable& prices);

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

// Dedups each source's rows (indexed by source) and joins them in registry order. Dedup warnings are
// appended to warnings.
std::vector<UsageRecord> dedup_sources(std::vector<std::vector<UsageRecord>> by_source, std::vector<Warning>& warnings);

// Adds rows, tokens and the latest time per source to scan. A source whose token total overflows
// gets the TokenOverflow note unless it already has one.
void add_row_stats(ScanStats& scan, const std::vector<UsageRecord>& records);

std::string format_diagnose(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language);
// Replaces the home directory, other absolute paths, the home's last segment, and transcript-like lines.
std::string scrub_problem_report(std::string_view text, std::string_view home);
std::string build_problem_report(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language,
                                 std::string_view os_name);
// If the pre-filled URL would be longer than limit, url is the blank issue page and prefilled is false.
IssueLink github_issue_link(std::string_view issue_page, std::string_view title, std::string_view body,
                            int limit = kGithubUrlLimit);

struct PriceUpdateResult {
    bool ok = false;
    std::string message;
    std::filesystem::path written;
};

// Downloads a public price snapshot. Refuses an empty data directory and any
// URL that is not https. This is the only network entry point in the program.
PriceUpdateResult update_prices(const std::filesystem::path& data_dir, std::string url);
const char* default_price_url();
// True only when body loads as a price table. A JSON object with no model rates is rejected.
bool price_snapshot_usable(std::string_view body, std::string& error);
// Replaces prices.json only after the body loads. A bad body leaves the previous file in place.
bool store_price_snapshot(const std::filesystem::path& data_dir, std::string_view body, std::string& error);

struct Settings {
    std::string language = "en";
    std::string cost_mode = "auto";
    std::string timezone = "local";
    std::string start_of_week = "monday";
    std::optional<int> ball_x;
    std::optional<int> ball_y;
    bool always_on_top = true;
    // 40 to 100. Used only while the ball is auto-hidden. Hover, drag, and an open panel stay fully opaque.
    // Applied in memory even when no data folder is selected.
    int opacity_percent = 100;
    // todayCost, todayTokens, or weekCost. A saved "icon" or any other value loads as todayCost.
    std::string ball_face = "todayCost";
    // Bits follow source_registry() mask_bit. A 0.2.2 file that stored 7 still means
    // Claude+Codex+Grok and leaves Pi and DeepSeek Harness off until the user checks them.
    // A missing key uses every current source.
    int ball_sources = kAllSourceMask;
    bool exclude_cn_holidays = false;
};

// Missing file yields defaults and writes nothing.
// default_language is used when settings.json is missing or has no valid language.
Settings load_settings(const std::filesystem::path& data_dir, std::string_view default_language = "en");
// Maps a system locale name such as "zh-CN" or "en_US.UTF-8" to a supported UI language ("zh" or "en").
std::string language_for_locale(std::string_view locale_name);
// Empty data_dir fails and writes nothing.
bool save_settings(const std::filesystem::path& data_dir, const Settings& settings, std::string& error);

// UTF-8 text for a path and back. Use these wherever a path becomes or comes from a std::string:
// on Windows path::string() and path(std::string) use the ANSI code page and can throw.
// Neither function throws for any input.
std::string path_to_utf8(const std::filesystem::path& path);
std::filesystem::path path_from_utf8(std::string_view text);

// Replaces file with data: writes file + ".tmp", flushes it to disk, then renames it over file.
// A crash leaves the old or the new content, never a truncated file. On failure the old file is
// untouched, the temp file is removed, and error holds a short reason.
bool write_file_atomic(const std::filesystem::path& file, std::string_view data, std::string& error);

std::filesystem::path executable_path();
std::filesystem::path portable_data_dir();
// Name of the per-session mutex that keeps one burndot.exe running per program folder. Copies in
// different folders have their own burndot-home.txt and data folder, so they may run side by side.
// The folder is compared without regard to ASCII case, slash direction or a trailing slash.
std::string single_instance_name(const std::filesystem::path& program_dir);
// Reads the pointer file beside the executable. Missing file yields empty. Never creates it.
std::filesystem::path read_saved_data_dir();
// Writes the pointer file beside the executable. This is an explicit user choice.
bool write_saved_data_dir(const std::filesystem::path& dir, std::string& error);

const char* tr(std::string_view language, std::string_view id);
// True when id is in the string table and both English and Chinese text are non-empty.
bool i18n_localized(std::string_view id);
// Every string the Settings window can show. The UI and the localization test share this list.
std::span<const char* const> settings_string_ids();
std::span<const char* const> panel_string_ids();

}  // namespace burndot
