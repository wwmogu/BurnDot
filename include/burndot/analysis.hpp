#pragma once

// What the Details window analyses: daily usage per source for the last 90 days, and for windows of 7,
// 30 and 90 days the totals against the window before, the cost split by token kind, and the usage per
// model and per project. Pure data built from the records in one pass; no Win32 types.
//
// Costs follow the report's cost mode exactly as the summaries count them (cost_of_record), so the
// totals here match the card. A model without a price is flagged, never counted as free.

#include "burndot/pricing.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/source.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

inline constexpr int kAnalysisDays = 90;
inline constexpr int kAnalysisWindowCount = 3;
inline constexpr std::array<int, kAnalysisWindowCount> kAnalysisWindowDays = {7, 30, 90};

struct UsageTotal {
    std::int64_t tokens = 0;
    double cost = 0;
    bool unpriced = false;  // some of it came from a model without a price, so `cost` is short
};

// Tokens and cost of a slice of usage by token kind. A cost the log recorded comes without a split and
// is kept apart in `logged_cost`; the parts add up to the slice's cost.
struct CostSplit {
    std::int64_t input_tokens = 0;
    std::int64_t output_tokens = 0;
    std::int64_t cache_write_tokens = 0;
    std::int64_t cache_read_tokens = 0;
    std::int64_t other_tokens = 0;  // tokens the log did not classify
    double input_cost = 0;
    double output_cost = 0;
    double cache_write_cost = 0;
    double cache_read_cost = 0;
    double logged_cost = 0;
    // The cache reads priced from the table (not logged costs), at the same requests' fresh input rate.
    double cache_read_as_input = 0;

    // Share of the prompt that came from the cache: reads / (input + cache writes + reads). Empty without
    // any prompt tokens.
    std::optional<double> cache_hit_rate() const;
    // What the cache reads saved against paying the fresh input rate for them. An estimate; never negative.
    double cache_saving() const;
};

struct ModelUsage {
    std::string model;
    int source_mask = 0;  // 1 << Source of every source that used it
    UsageTotal usage;
};

struct ProjectUsage {
    std::string label;  // project_label(); empty for usage without a project
    int source_mask = 0;
    int sessions = 0;  // distinct sessions in the window
    UsageTotal usage;
};

struct AnalysisWindow {
    int days = 0;
    int from_ymd = 0;   // first local day, inclusive
    int until_ymd = 0;  // today
    UsageTotal total;
    // The same number of days just before `from_ymd`, for the change against the window before.
    UsageTotal previous;
    std::array<UsageTotal, kSourceCount> sources{};
    CostSplit split;
    // Highest cost first, then most tokens, then by name.
    std::vector<ModelUsage> models;
    // Highest cost first, then most tokens, then by label; the row without a project last.
    std::vector<ProjectUsage> projects;
};

struct AnalysisDay {
    int ymd = 0;
    std::array<UsageTotal, kSourceCount> sources{};
};

struct Analysis {
    bool valid = false;
    std::string error;  // the report options did not parse (time zone, week start)
    int today_ymd = 0;
    // kAnalysisDays local days, oldest first; the last one is today. Days without usage are zeros.
    std::vector<AnalysisDay> days;
    // Windows of kAnalysisWindowDays days ending today, in that order.
    std::array<AnalysisWindow, kAnalysisWindowCount> windows{};
    // A token sum did not fit; the numbers stop short.
    bool overflow = false;
};

// `home` is the user's home folder (ScanStats::home); it is used only to shorten project names.
Analysis build_analysis(const std::vector<UsageRecord>& records, const PriceTable& prices, const ReportOptions& options,
                        std::int64_t now_ms, std::string_view home);

// The name a project is shown by: its folder name, never a full path. A path keeps its last folder. An
// encoded folder name (Claude's "-home-alice-acme", Pi's "--home-alice-acme--") drops the encoded home
// folder in front of it, or else a drive ("C--"), so what is left names the folders under home. "~" when
// the project is home itself, as a path or encoded. Anything else is returned as it is.
std::string project_label(std::string_view project, std::string_view home);

// Where a logged weekly limit ends up at its reset if use keeps the average rate it had so far in this
// window (from the window's start to when the snapshot was logged). It does not model time of day or
// weekends: it is an estimate, and the window says so.
struct LimitForecast {
    bool known = false;            // false: no reset time or window length, the reset has passed, or too early to say
    double used_percent = 0;       // as logged
    double projected_percent = 0;  // at the reset
    // When it reaches 100 % at that rate, if that is before the reset; 0 otherwise. The logged time when the
    // limit was already used up.
    std::int64_t runs_out_ms = 0;
    std::int64_t resets_at_ms = 0;
};
// Less than this share of the window gone (about half a day of a week) is too early to say.
inline constexpr double kLimitForecastMinShare = 1.0 / 14.0;
LimitForecast forecast_limit(const LimitSnapshot& limit, std::int64_t now_ms);

// The change from `before` to `now` as a ratio (0.25 is 25 % more). Empty when `before` is zero.
std::optional<double> change_ratio(double now, double before);

}  // namespace burndot
