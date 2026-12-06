#include "test_runner.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "burndot/analysis.hpp"
#include "burndot/pricing.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

namespace {

using burndot::Source;

constexpr std::int64_t kDay = 86'400'000;

std::int64_t at(const char* text) {
    std::int64_t value = 0;
    CHECK(burndot::parse_timestamp_ms(text, value));
    return value;
}

const std::int64_t kNow = at("2026-11-30T12:00:00Z");

// Codex rows are priced from the table; gpt-5 is $1.25 / $10 per million input / output, $0.125 cache read.
burndot::UsageRecord codex(std::int64_t stamp, std::int64_t input, const char* project = "/home/alice/acme",
                           const char* model = "gpt-5") {
    burndot::UsageRecord out;
    out.source = Source::Codex;
    out.session_id = "s1";
    out.project = project;
    out.model = model;
    out.timestamp_ms = stamp;
    out.input_tokens = input;
    return out;
}

// Claude logs its cost, which the report uses as is.
burndot::UsageRecord claude(std::int64_t stamp, std::int64_t input, double cost, const char* project) {
    burndot::UsageRecord out;
    out.source = Source::Claude;
    out.session_id = "c1";
    out.project = project;
    out.model = "claude-sonnet-4-5";
    out.timestamp_ms = stamp;
    out.input_tokens = input;
    out.stored_cost_usd = cost;
    return out;
}

burndot::Analysis analyse(const std::vector<burndot::UsageRecord>& records, const char* home = "/home/alice") {
    burndot::PriceTable prices;
    CHECK(prices.load_embedded());
    burndot::ReportOptions options;
    options.timezone = "UTC";
    return burndot::build_analysis(records, prices, options, kNow, home);
}

const burndot::AnalysisWindow& window(const burndot::Analysis& analysis, int days) {
    for (const auto& w : analysis.windows)
        if (w.days == days) return w;
    throw test::Fail("no window");
}

}  // namespace

TEST(analysis_days_run_oldest_first_and_end_today) {
    const auto result = analyse({codex(kNow - 2 * kDay, 1000), codex(kNow, 500), codex(kNow - 90 * kDay, 7)});
    CHECK(result.valid);
    CHECK_EQ(result.days.size(), static_cast<std::size_t>(burndot::kAnalysisDays));
    CHECK_EQ(result.days.back().ymd, 20261130);
    CHECK_EQ(result.days.front().ymd, 20260902);
    const auto codex_i = static_cast<std::size_t>(burndot::source_index(Source::Codex));
    CHECK_EQ(result.days.back().sources[codex_i].tokens, 500);
    CHECK_EQ(result.days[result.days.size() - 3].sources[codex_i].tokens, 1000);
    CHECK_EQ(result.days[result.days.size() - 2].sources[codex_i].tokens, 0);
    // 90 days ago is outside the daily series but inside the 90-day window's previous window.
    CHECK_EQ(window(result, 90).total.tokens, 1500);
    CHECK_EQ(window(result, 90).previous.tokens, 7);
}

TEST(analysis_windows_compare_with_the_window_before) {
    const auto result =
        analyse({codex(kNow, 2'000'000), codex(kNow - 6 * kDay, 1'000'000), codex(kNow - 7 * kDay, 1'000'000),
                 codex(kNow - 13 * kDay, 1'000'000), codex(kNow - 14 * kDay, 9)});
    const auto& week = window(result, 7);
    CHECK_EQ(week.from_ymd, 20261124);
    CHECK_EQ(week.until_ymd, 20261130);
    CHECK_EQ(week.total.tokens, 3'000'000);
    CHECK_EQ(week.previous.tokens, 2'000'000);
    CHECK_NEAR(week.total.cost, 3.75, 1e-9);
    CHECK_NEAR(*burndot::change_ratio(week.total.cost, week.previous.cost), 0.5, 1e-9);
    CHECK(!burndot::change_ratio(1.0, 0.0));
    CHECK_EQ(window(result, 30).total.tokens, 5'000'009);
    CHECK_EQ(window(result, 30).previous.tokens, 0);
}

TEST(analysis_future_and_untimed_rows_are_left_out) {
    const auto result = analyse({codex(kNow + 2 * kDay, 100), codex(0, 100), codex(kNow, 1)});
    CHECK_EQ(window(result, 7).total.tokens, 1);
}

TEST(analysis_models_merge_across_sources_and_rank_by_cost) {
    auto shared = claude(kNow, 10, 0.50, "-home-alice-acme");
    shared.model = "gpt-5";
    const auto result = analyse({codex(kNow, 1'000'000), shared, codex(kNow, 100, "/home/alice/acme", "o3-mini"),
                                 claude(kNow, 5, 2.0, "-home-alice-acme")});
    const auto& models = window(result, 7).models;
    CHECK_EQ(models.size(), static_cast<std::size_t>(3));
    CHECK_EQ(models[0].model, std::string("claude-sonnet-4-5"));
    CHECK_EQ(models[1].model, std::string("gpt-5"));
    CHECK_NEAR(models[1].usage.cost, 1.75, 1e-9);
    CHECK_EQ(models[1].usage.tokens, 1'000'010);
    CHECK_EQ(models[1].source_mask, (1 << static_cast<int>(Source::Codex)) | (1 << static_cast<int>(Source::Claude)));
}

TEST(analysis_unpriced_models_are_flagged_not_free) {
    const auto result = analyse({codex(kNow, 1000, "/home/alice/acme", "example-unpriced-model")});
    const auto& week = window(result, 7);
    CHECK(week.total.unpriced);
    CHECK(week.models[0].usage.unpriced);
    CHECK(week.projects[0].usage.unpriced);
    CHECK(result.days.back().sources[static_cast<std::size_t>(burndot::source_index(Source::Codex))].unpriced);
}

TEST(analysis_projects_are_named_by_folder_and_count_sessions) {
    auto other_session = codex(kNow, 10);
    other_session.session_id = "s2";
    const auto result = analyse({codex(kNow, 10), other_session, claude(kNow, 5, 1.0, "-home-alice-acme"),
                                 claude(kNow, 5, 2.0, "-home-alice-code-web-app"), codex(kNow, 1, "")});
    const auto& projects = window(result, 7).projects;
    CHECK_EQ(projects.size(), static_cast<std::size_t>(3));
    CHECK_EQ(projects[0].label, std::string("code-web-app"));
    CHECK_EQ(projects[1].label, std::string("acme"));
    CHECK_EQ(projects[1].sessions, 3);
    CHECK_EQ(projects[1].usage.tokens, 25);
    CHECK_EQ(projects[2].label, std::string(""));
    for (const auto& project : projects) CHECK(project.label.find("alice") == std::string::npos);
}

TEST(analysis_project_labels_never_show_full_paths) {
    using burndot::project_label;
    CHECK_EQ(project_label("/home/alice/acme", "/home/alice"), std::string("acme"));
    CHECK_EQ(project_label("C:\\Users\\alice\\acme\\", "C:\\Users\\alice"), std::string("acme"));
    CHECK_EQ(project_label("-home-alice-acme", "/home/alice"), std::string("acme"));
    CHECK_EQ(project_label("c--Users-alice-work-acme", "C:\\Users\\alice"), std::string("work-acme"));
    CHECK_EQ(project_label("--home-alice-acme--", "/home/alice"), std::string("acme"));
    CHECK_EQ(project_label("-home-alice", "/home/alice"), std::string("~"));
    CHECK_EQ(project_label("/home/alice", "/home/alice"), std::string("~"));
    CHECK_EQ(project_label("/home/alice/", "/home/alice"), std::string("~"));
    CHECK_EQ(project_label("c:\\users\\Alice", "C:\\Users\\alice\\"), std::string("~"));
    CHECK_EQ(project_label("/home/alice/acme", "/home/alice/"), std::string("acme"));
    CHECK_EQ(project_label("D--src-acme", "C:\\Users\\alice"), std::string("src-acme"));
    CHECK_EQ(project_label("-home-alicex-acme", "/home/alice"), std::string("home-alicex-acme"));
    CHECK_EQ(project_label("acme", "/home/alice"), std::string("acme"));
    CHECK_EQ(project_label("", "/home/alice"), std::string(""));
    CHECK_EQ(project_label("-home-alice-acme", ""), std::string("home-alice-acme"));
}

TEST(analysis_cost_split_adds_up_and_estimates_the_cache_saving) {
    auto row = codex(kNow, 1'000'000);
    row.output_tokens = 100'000;
    row.cache_read_tokens = 3'000'000;
    const auto result = analyse({row, claude(kNow, 1000, 0.25, "-home-alice-acme")});
    const auto& split = window(result, 7).split;
    CHECK_NEAR(split.input_cost, 1.25, 1e-9);
    CHECK_NEAR(split.output_cost, 1.0, 1e-9);
    CHECK_NEAR(split.cache_read_cost, 0.375, 1e-9);
    CHECK_NEAR(split.cache_write_cost, 0.0, 1e-12);
    CHECK_NEAR(split.logged_cost, 0.25, 1e-9);
    CHECK_NEAR(
        split.input_cost + split.output_cost + split.cache_read_cost + split.cache_write_cost + split.logged_cost,
        window(result, 7).total.cost, 1e-9);
    // Three million cache reads at $1.25 fresh instead of $0.125.
    CHECK_NEAR(split.cache_saving(), 3.375, 1e-9);
    CHECK_EQ(split.input_tokens, 1'001'000);
    CHECK_NEAR(*split.cache_hit_rate(), 3'000'000.0 / 4'001'000.0, 1e-12);
    CHECK(!burndot::CostSplit{}.cache_hit_rate());
}

TEST(analysis_cost_matches_the_summary) {
    std::vector<burndot::UsageRecord> rows;
    for (int i = 0; i < 40; ++i) {
        auto row = codex(kNow - i * kDay / 2, 1000 + i * 37);
        row.output_tokens = 300 + i;
        row.cache_read_tokens = 5000 + i * 11;
        rows.push_back(row);
        rows.push_back(claude(kNow - i * kDay / 3, 50 + i, 0.01 * i, "-home-alice-acme"));
    }
    burndot::PriceTable prices;
    CHECK(prices.load_embedded());
    burndot::ReportOptions options;
    options.timezone = "UTC";
    const auto summary = burndot::summarize_current(rows, prices, options, kNow);
    const auto result = burndot::build_analysis(rows, prices, options, kNow, "/home/alice");
    CHECK_NEAR(window(result, 7).total.cost, summary.days7.total.cost, 1e-9);
    CHECK_EQ(window(result, 7).total.tokens, summary.days7.total.total_tokens);
    CHECK_NEAR(window(result, 30).total.cost, summary.days30.total.cost, 1e-9);
}

TEST(analysis_bad_time_zone_is_an_error) {
    burndot::PriceTable prices;
    burndot::ReportOptions options;
    options.timezone = "Nowhere/Never";
    const auto result = burndot::build_analysis({}, prices, options, kNow, "");
    CHECK(!result.valid);
    CHECK(!result.error.empty());
}

namespace {
constexpr std::int64_t kWeekMinutes = 7 * 24 * 60;
burndot::LimitSnapshot limit(double used, std::int64_t observed, std::int64_t resets) {
    burndot::LimitSnapshot out;
    out.used_percent = used;
    out.observed_ms = observed;
    out.window_minutes = kWeekMinutes;
    out.resets_at_ms = resets;
    return out;
}
}  // namespace

TEST(limit_forecast_projects_the_average_rate_to_the_reset) {
    const std::int64_t start = at("2026-11-23T00:00:00Z");
    const std::int64_t reset = start + 7 * kDay;
    // Two days in, 20 % used: 70 % at the reset, never runs out.
    auto slow = burndot::forecast_limit(limit(20, start + 2 * kDay, reset), start + 3 * kDay);
    CHECK(slow.known);
    CHECK_NEAR(slow.projected_percent, 70.0, 1e-9);
    CHECK_EQ(slow.runs_out_ms, 0);
    CHECK_EQ(slow.resets_at_ms, reset);
    // Two days in, 40 %: 140 % at the reset, 100 % after five days.
    auto fast = burndot::forecast_limit(limit(40, start + 2 * kDay, reset), start + 2 * kDay);
    CHECK_NEAR(fast.projected_percent, 140.0, 1e-9);
    CHECK_EQ(fast.runs_out_ms, start + 5 * kDay);
    // Already used up: it ran out when it was logged.
    auto spent = burndot::forecast_limit(limit(100, start + 4 * kDay, reset), start + 5 * kDay);
    CHECK(spent.known);
    CHECK_EQ(spent.runs_out_ms, start + 4 * kDay);
}

TEST(limit_forecast_says_nothing_when_it_cannot_know) {
    const std::int64_t start = at("2026-11-23T00:00:00Z");
    const std::int64_t reset = start + 7 * kDay;
    // Too early: under half a day of the week.
    CHECK(!burndot::forecast_limit(limit(5, start + kDay / 4, reset), start + kDay).known);
    CHECK(burndot::forecast_limit(limit(5, start + kDay / 2, reset), start + kDay).known);
    // The reset has passed, so the logged percent no longer holds.
    CHECK(!burndot::forecast_limit(limit(50, start + 3 * kDay, reset), reset).known);
    // No reset time or window length.
    CHECK(!burndot::forecast_limit(limit(50, start + 3 * kDay, 0), start + 3 * kDay).known);
    auto no_window = limit(50, start + 3 * kDay, reset);
    no_window.window_minutes = 0;
    CHECK(!burndot::forecast_limit(no_window, start + 3 * kDay).known);
    // A snapshot logged before its window began does not fit it.
    CHECK(!burndot::forecast_limit(limit(50, start - kDay, reset), start + kDay).known);
}
