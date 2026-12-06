#pragma once

// Reports and summaries by period, and their JSON and text output.

#include "burndot/pace.hpp"
#include "burndot/pricing.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace burndot {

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
    // Usage so far today and by the same time of day on recent days, for classify_pace. Not part of
    // the JSON or text output.
    PaceHistory pace;
    std::vector<std::string> unpriced_models;
    std::vector<std::string> notes;
    std::string error;
    // The "now" this summary was built for.
    std::int64_t now_ms = 0;
    // The latest weekly-limit snapshot per source (ScanStats::weekly_limits), set by the caller. Written to
    // the text output and, in the summary object, to the JSON output as <source>WeeklyLimit.
    std::optional<LimitSnapshot> weekly_limits[kSourceCount];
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

Report build_report(const std::vector<UsageRecord>& records, const PriceTable& prices, const ReportOptions& options);

// What one record adds to a period's cost in options' cost mode, exactly as reports and summaries count it.
struct RecordCost {
    double usd = 0;
    // A price was needed and the model has none: the model is named, never counted as free.
    bool unpriced = false;
    // usd is the cost the log recorded, which says nothing about how it splits.
    bool logged = false;
    // usd came from the price table; `parts` says how it splits by token kind.
    bool split = false;
    PriceTable::QuoteParts parts;
};
RecordCost cost_of_record(const UsageRecord& record, const PriceTable& prices, const ReportOptions& options);
Summary summarize_current(const std::vector<UsageRecord>& records, const PriceTable& prices,
                          const ReportOptions& options, std::int64_t now_ms);
SummaryBucket summarize_span(const std::vector<PeriodRow>& daily, DateSpan span);

// schemaVersion 1. section controls which period arrays are emitted.
std::string report_to_json(const Report& report, const Summary* summary, const ReportOptions& options);
std::string report_to_text(const Summary& summary, const Report& report, std::string_view language);

// A span of time as the card and the text output write it: "2d 5h", "5h 12m", "12m", "<1m" (Chinese:
// "2天5小时" and so on). Negative spans read as zero.
std::string duration_text(std::int64_t ms, std::string_view language);

// One line on a logged weekly limit as it stands at now_ms: the percent used, the time left until it
// resets, and how old the snapshot is. When the reset time has passed since the snapshot, the old
// percent no longer holds, so the line says the limit has reset instead.
std::string weekly_limit_text(const LimitSnapshot& limit, std::int64_t now_ms, std::string_view language);
// The line burndot-cli --statusline prints for Claude's weekly limit: percent used and, when known and still
// ahead, the time to the reset.
std::string statusline_weekly_text(const LimitSnapshot& limit, std::int64_t now_ms, std::string_view language);

}  // namespace burndot
