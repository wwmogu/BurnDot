#include "test_runner.hpp"

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "burndot/ball_readout.hpp"
#include "burndot/pace.hpp"
#include "burndot/panel_model.hpp"
#include "burndot/pricing.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

namespace {

using burndot::Pace;
using burndot::PaceMetric;
using burndot::Source;

constexpr std::int64_t kDay = 86'400'000;

std::int64_t at(const char* text) {
    std::int64_t value = 0;
    CHECK(burndot::parse_timestamp_ms(text, value));
    return value;
}

// Claude logs its cost, so with a stored cost the report uses it as is: no price lookup.
burndot::UsageRecord row(std::int64_t stamp, std::int64_t tokens, double cost, Source source = Source::Claude,
                         const char* model = "claude-sonnet-4-5") {
    burndot::UsageRecord out;
    out.source = source;
    out.session_id = "s1";
    out.project = "/home/alice/acme";
    out.model = model;
    out.timestamp_ms = stamp;
    out.input_tokens = tokens;
    if (source == Source::Claude || source == Source::Grok) out.stored_cost_usd = cost;
    return out;
}

// A Codex row for a model the price table does not know: its cost is unknown.
burndot::UsageRecord unpriced(std::int64_t stamp, std::int64_t tokens) {
    return row(stamp, tokens, 0, Source::Codex, "example-unpriced-model");
}

burndot::Summary summarize(const std::vector<burndot::UsageRecord>& records, std::int64_t now,
                           const char* zone = "UTC") {
    burndot::PriceTable prices;
    CHECK(prices.load_embedded());
    burndot::ReportOptions options;
    options.mode = burndot::CostMode::Auto;
    options.timezone = zone;
    return burndot::summarize_current(records, prices, options, now);
}

Pace pace(const std::vector<burndot::UsageRecord>& records, std::int64_t now, PaceMetric metric,
          const char* zone = "UTC", int mask = burndot::kAllSourceMask) {
    return burndot::classify_pace(summarize(records, now, zone).pace, metric, mask);
}

// Today is Monday 2026-06-15 and it is 10:00 UTC. `days` earlier days each used `tokens` tokens and
// `cost` dollars at 09:00, and today has `today_tokens` and `today_cost` at 08:00.
std::vector<burndot::UsageRecord> history(int days, std::int64_t tokens, double cost, std::int64_t today_tokens,
                                          double today_cost) {
    std::vector<burndot::UsageRecord> out;
    const std::int64_t nine = at("2026-06-15T09:00:00Z");
    for (int i = 1; i <= days; ++i) out.push_back(row(nine - i * kDay, tokens, cost));
    if (today_tokens != 0 || today_cost != 0) out.push_back(row(at("2026-06-15T08:00:00Z"), today_tokens, today_cost));
    return out;
}

const std::int64_t kNow = at("2026-06-15T10:00:00Z");

}  // namespace

TEST(pace_needs_enough_history) {
    CHECK(Pace::Unknown == pace(history(4, 100, 1.0, 100, 1.0), kNow, PaceMetric::Tokens));
    CHECK(Pace::Unknown == pace(history(4, 100, 1.0, 100, 1.0), kNow, PaceMetric::Cost));
    CHECK(Pace::Near == pace(history(5, 100, 1.0, 100, 1.0), kNow, PaceMetric::Tokens));
    CHECK(Pace::Near == pace(history(5, 100, 1.0, 100, 1.0), kNow, PaceMetric::Cost));
    // Only the previous kPaceHistoryDays count: older days are not history.
    auto old = history(0, 0, 0, 100, 1.0);
    const std::int64_t nine = at("2026-06-15T09:00:00Z");
    for (int i = burndot::kPaceHistoryDays + 1; i <= burndot::kPaceHistoryDays + 10; ++i)
        old.push_back(row(nine - i * kDay, 100, 1.0));
    CHECK(Pace::Unknown == pace(old, kNow, PaceMetric::Tokens));
    // An empty or failed summary knows nothing.
    CHECK(Pace::Unknown == burndot::classify_pace(burndot::PaceHistory{}, PaceMetric::Tokens, burndot::kAllSourceMask));
}

TEST(pace_leaves_idle_days_out_of_the_baseline) {
    // Five working days in the last two weeks; the other nine (weekends, days off) had no usage.
    std::vector<burndot::UsageRecord> records;
    const std::int64_t nine = at("2026-06-15T09:00:00Z");
    for (int i : {1, 2, 3, 4, 5}) records.push_back(row(nine - (i + (i > 2 ? 2 : 0)) * kDay, 100, 1.0));
    records.push_back(row(at("2026-06-15T08:00:00Z"), 100, 1.0));
    // Counted as zeros, the nine idle days would make the median 0 and today "above".
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Tokens));
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Cost));
    // A day whose usage all came later in the day is still a usage day, with nothing by this time.
    for (int i : {8, 9, 10, 11, 12, 13}) records.push_back(row(at("2026-06-15T20:00:00Z") - i * kDay, 500, 5.0));
    CHECK(Pace::Above == pace(records, kNow, PaceMetric::Tokens));  // median of 5 x 100 and 6 x 0 is 0
}

TEST(pace_thresholds) {
    // Baseline 100 tokens and $1.00 by this time of day.
    CHECK(Pace::Above == pace(history(7, 100, 1.0, 130, 1.3), kNow, PaceMetric::Tokens));
    CHECK(Pace::Above == pace(history(7, 100, 1.0, 130, 1.3), kNow, PaceMetric::Cost));
    CHECK(Pace::Near == pace(history(7, 100, 1.0, 129, 1.29), kNow, PaceMetric::Tokens));
    CHECK(Pace::Near == pace(history(7, 100, 1.0, 129, 1.29), kNow, PaceMetric::Cost));
    CHECK(Pace::Near == pace(history(7, 100, 1.0, 71, 0.71), kNow, PaceMetric::Tokens));
    CHECK(Pace::Near == pace(history(7, 100, 1.0, 71, 0.71), kNow, PaceMetric::Cost));
    CHECK(Pace::Below == pace(history(7, 100, 1.0, 70, 0.7), kNow, PaceMetric::Tokens));
    CHECK(Pace::Below == pace(history(7, 100, 1.0, 70, 0.7), kNow, PaceMetric::Cost));
    CHECK(Pace::Below == pace(history(7, 100, 1.0, 0, 0), kNow, PaceMetric::Tokens));
    CHECK(Pace::Above == pace(history(7, 100, 1.0, 1000, 10.0), kNow, PaceMetric::Tokens));

    // The median, not the mean: one huge day does not move the baseline.
    auto records = history(6, 100, 1.0, 100, 1.0);
    records.push_back(row(at("2026-06-15T09:00:00Z") - 7 * kDay, 1'000'000, 1000.0));
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Tokens));
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Cost));
    // An even count takes the mean of the middle two: 100, 100, 100, 200, 200, 200 -> 150.
    std::vector<burndot::UsageRecord> even;
    for (int i = 1; i <= 6; ++i) even.push_back(row(at("2026-06-15T09:00:00Z") - i * kDay, i <= 3 ? 100 : 200, 0));
    even.push_back(row(at("2026-06-15T08:00:00Z"), 195, 0));
    CHECK(Pace::Above == pace(even, kNow, PaceMetric::Tokens));  // 195 / 150 = 1.3
    even.back().input_tokens = 105;
    CHECK(Pace::Below == pace(even, kNow, PaceMetric::Tokens));  // 105 / 150 = 0.7
}

TEST(pace_with_a_zero_baseline) {
    // Every recent day had usage, but only after 10:00.
    std::vector<burndot::UsageRecord> records;
    for (int i = 1; i <= 7; ++i) records.push_back(row(at("2026-06-15T15:00:00Z") - i * kDay, 100, 1.0));
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Tokens));
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Cost));
    records.push_back(row(at("2026-06-15T09:59:00Z"), 1, 0.01));
    CHECK(Pace::Above == pace(records, kNow, PaceMetric::Tokens));
    CHECK(Pace::Above == pace(records, kNow, PaceMetric::Cost));
}

TEST(pace_cost_is_unknown_with_an_unpriced_model) {
    // On a baseline day, even after this time of day: the cost of that day is not known.
    auto records = history(7, 100, 1.0, 100, 1.0);
    records.push_back(unpriced(at("2026-06-15T22:00:00Z") - 3 * kDay, 50));
    CHECK(Pace::Unknown == pace(records, kNow, PaceMetric::Cost));
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Tokens));
    // Today so far.
    records = history(7, 100, 1.0, 100, 1.0);
    records.push_back(unpriced(at("2026-06-15T07:00:00Z"), 30));
    CHECK(Pace::Unknown == pace(records, kNow, PaceMetric::Cost));
    CHECK(Pace::Above == pace(records, kNow, PaceMetric::Tokens));  // 130 / 100
    // Left out by the ball's source choice, the unpriced source does not matter.
    const int claude_only = 1 << static_cast<int>(Source::Claude);
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Cost, "UTC", claude_only));
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Tokens, "UTC", claude_only));
    // An unpriced row on an idle day outside the window, or older than the history, changes nothing.
    records = history(7, 100, 1.0, 100, 1.0);
    records.push_back(unpriced(at("2026-06-15T09:00:00Z") - 20 * kDay, 30));
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Cost));
}

TEST(pace_counts_only_what_happened_by_now) {
    auto records = history(7, 100, 1.0, 100, 1.0);
    // Later today (a clock ahead of now) does not count yet.
    records.push_back(row(kNow + 1, 1000, 10.0));
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Tokens));
    // Exactly now does.
    records.push_back(row(kNow, 30, 0.3));
    CHECK(Pace::Above == pace(records, kNow, PaceMetric::Tokens));
    // On earlier days, usage after this time of day is left out; at this time of day it counts.
    records = history(7, 100, 1.0, 100, 1.0);
    for (int i = 1; i <= 7; ++i) records.push_back(row(kNow + 60'000 - i * kDay, 1000, 10.0));
    CHECK(Pace::Near == pace(records, kNow, PaceMetric::Tokens));
    for (int i = 1; i <= 7; ++i) records.push_back(row(kNow - i * kDay, 100, 1.0));
    CHECK(Pace::Below == pace(records, kNow, PaceMetric::Tokens));  // 100 / 200
}

TEST(pace_uses_the_report_time_zone) {
    // UTC+8. Now is 09:00 on 2026-06-15 local, 01:00 UTC.
    const std::int64_t now = at("2026-06-15T01:00:00Z");
    std::vector<burndot::UsageRecord> records;
    // 08:00 local on each of the previous seven local days.
    for (int i = 1; i <= 7; ++i) records.push_back(row(at("2026-06-15T00:00:00Z") - i * kDay, 100, 1.0));
    // 23:30 local yesterday: a UTC clock would call it today, and at 15:30 it is after 09:00.
    records.push_back(row(at("2026-06-14T15:30:00Z"), 500, 5.0));
    // 00:00 local today: just after midnight counts for today.
    records.push_back(row(at("2026-06-14T16:00:00Z"), 100, 1.0));
    CHECK(Pace::Near == pace(records, now, PaceMetric::Tokens, "UTC+8"));
    CHECK(Pace::Near == pace(records, now, PaceMetric::Cost, "UTC+8"));
    // In UTC the same rows say something else: today (2026-06-15 UTC) has had nothing yet.
    CHECK(Pace::Below == pace(records, now, PaceMetric::Tokens, "UTC"));

    // One minute after local midnight: only rows from 00:00 to 00:01 on earlier days count.
    const std::int64_t midnight = at("2026-06-14T16:01:00Z");
    std::vector<burndot::UsageRecord> early;
    for (int i = 1; i <= 7; ++i) {
        early.push_back(row(at("2026-06-14T16:00:00Z") - i * kDay, 100, 1.0));  // 00:00 local
        early.push_back(row(at("2026-06-14T15:59:00Z") - i * kDay, 900, 9.0));  // 23:59 local the day before
    }
    early.push_back(row(at("2026-06-14T16:00:30Z"), 100, 1.0));
    CHECK(Pace::Near == pace(early, midnight, PaceMetric::Tokens, "UTC+8"));
}

TEST(pace_compares_wall_clock_time_across_dst) {
    // New York moved to daylight time on Sunday 2026-03-08. Now is 10:00 EDT on 2026-03-12 (14:00 UTC).
    const std::int64_t now = at("2026-03-12T14:00:00Z");
    std::vector<burndot::UsageRecord> records;
    // 09:30 local on each of 2026-03-02 .. 2026-03-07 (EST, 14:30 UTC) and 2026-03-09 .. 2026-03-11 (EDT,
    // 13:30 UTC). Compared by UTC time of day, the EST rows would fall after now.
    for (int day = 2; day <= 7; ++day) {
        const std::string stamp = "2026-03-0" + std::to_string(day) + "T14:30:00Z";
        records.push_back(row(at(stamp.c_str()), 100, 1.0));
    }
    for (int day = 9; day <= 11; ++day) {
        const std::string stamp = "2026-03-" + std::string(day < 10 ? "0" : "") + std::to_string(day) + "T13:30:00Z";
        records.push_back(row(at(stamp.c_str()), 100, 1.0));
    }
    // 10:30 EST on 2026-03-06 is after 10:00: left out.
    records.push_back(row(at("2026-03-06T15:30:00Z"), 1000, 10.0));
    // The DST day itself: 09:00 EDT (13:00 UTC) counts.
    records.push_back(row(at("2026-03-08T13:00:00Z"), 100, 1.0));
    records.push_back(row(at("2026-03-12T13:00:00Z"), 100, 1.0));  // today, 09:00 EDT
    CHECK(Pace::Near == pace(records, now, PaceMetric::Tokens, "America/New_York"));
    CHECK(Pace::Near == pace(records, now, PaceMetric::Cost, "America/New_York"));
}

TEST(pace_tokens_overflow_is_unknown) {
    auto records = history(7, 100, 1.0, 0, 0);
    const std::int64_t big = std::numeric_limits<std::int64_t>::max() / 2 + 1;
    records.push_back(row(at("2026-06-15T07:00:00Z"), big, 0));
    records.push_back(row(at("2026-06-15T07:30:00Z"), big, 0));
    CHECK(Pace::Unknown == pace(records, kNow, PaceMetric::Tokens));
}

TEST(pace_on_the_ball) {
    burndot::PanelModelInput input;
    input.scan.sources[static_cast<int>(Source::Claude)].status = burndot::SourceStatus::Ok;
    input.have_update = true;
    input.pace = summarize(history(7, 100, 1.0, 40, 2.0), kNow).pace;
    input.face = burndot::BallFace::TodayCost;
    CHECK(Pace::Above == burndot::build_panel_model(input).ball_pace);
    input.face = burndot::BallFace::TodayTokens;
    CHECK(Pace::Below == burndot::build_panel_model(input).ball_pace);
    input.face = burndot::BallFace::WeekCost;
    CHECK(Pace::Unknown == burndot::build_panel_model(input).ball_pace);
    input.face = burndot::BallFace::TodayTokens;
    input.scan_failed = true;
    CHECK(Pace::Unknown == burndot::build_panel_model(input).ball_pace);
    input.scan_failed = false;
    input.loading = true;
    input.have_update = false;
    CHECK(Pace::Unknown == burndot::build_panel_model(input).ball_pace);  // the first scan
    input.have_update = true;
    CHECK(Pace::Below == burndot::build_panel_model(input).ball_pace);  // a later scan keeps the numbers
    CHECK(std::string(burndot::pace_sentence_id(Pace::Above)) == "paceAbove");
    CHECK(burndot::pace_sentence_id(Pace::Unknown) == nullptr);
}
