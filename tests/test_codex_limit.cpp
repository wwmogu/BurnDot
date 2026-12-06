// The Codex weekly limit (#230): read from the rate_limits on token_count events, carried through the
// cache, and written as a countdown.

#include "test_runner.hpp"

#include "burndot/panel_model.hpp"
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "fixture_files.hpp"

#include <filesystem>
#include <string>

namespace {

const int codex = burndot::source_index(burndot::Source::Codex);

std::int64_t stamp(const char* text) {
    std::int64_t ms = 0;
    CHECK(burndot::parse_timestamp_ms(text, ms));
    return ms;
}

// A token_count line with a rate_limits object (synthetic).
std::string count_line(const std::string& time, const std::string& limits, bool with_usage = true) {
    const std::string info = with_usage ? "{\"last_token_usage\":{\"input_tokens\":10,\"output_tokens\":2}}" : "null";
    return "{\"timestamp\":\"" + time +
           "\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\",\"info\":" + info +
           ",\"rate_limits\":" + limits + "}}\n";
}

std::string limits(double primary_used, double weekly_used, std::int64_t weekly_resets_s) {
    return "{\"primary\":{\"used_percent\":" + std::to_string(primary_used) +
           ",\"window_minutes\":300,\"resets_at\":1700000000},\"secondary\":{\"used_percent\":" +
           std::to_string(weekly_used) + ",\"window_minutes\":10080,\"resets_at\":" + std::to_string(weekly_resets_s) +
           "}}";
}

constexpr const char* kTask =
    "{\"timestamp\":\"2026-12-01T00:00:00Z\",\"type\":\"event_msg\",\"payload\":{\"type\":"
    "\"task_started\"}}\n";

}  // namespace

TEST(codex_weekly_limit_comes_from_the_latest_token_count) {
    const std::int64_t resets = stamp("2026-12-05T00:00:00Z") / 1000;
    const std::string text = std::string(kTask) + count_line("2026-12-01T01:00:00Z", limits(10, 20, resets)) +
                             count_line("2026-12-01T03:00:00Z", limits(50, 41.4, resets)) +
                             // A line with no usage (info null) still carries the limits.
                             count_line("2026-12-01T02:00:00Z", limits(30, 30, resets), false);
    const auto parsed = burndot::parse_codex_jsonl(text, "/home/alice/.codex/sessions/a.jsonl", 0);
    CHECK(parsed.weekly_limit.has_value());
    CHECK_EQ(parsed.weekly_limit->observed_ms, stamp("2026-12-01T03:00:00Z"));
    CHECK_NEAR(parsed.weekly_limit->used_percent, 41.4, 1e-9);
    CHECK_EQ(parsed.weekly_limit->window_minutes, 10080);
    CHECK_EQ(parsed.weekly_limit->resets_at_ms, resets * 1000);
    CHECK_EQ(parsed.records.size(), 2u);
}

TEST(codex_weekly_limit_is_found_by_window_length_and_in_camel_case) {
    // The weekly window under "primary" is found by its length; a 5-hour window is never taken.
    const std::string swapped =
        std::string(kTask) + count_line("2026-12-01T01:00:00Z",
                                        "{\"primary\":{\"usedPercent\":12,\"windowMinutes\":10080,\"resetsAt\":"
                                        "1796500000},\"secondary\":{\"used_percent\":90,\"window_minutes\":300}}");
    auto parsed = burndot::parse_codex_jsonl(swapped, "a.jsonl", 0);
    CHECK(parsed.weekly_limit.has_value());
    CHECK_NEAR(parsed.weekly_limit->used_percent, 12, 1e-9);
    CHECK_EQ(parsed.weekly_limit->resets_at_ms, 1796500000LL * 1000);

    // No window length: only the secondary window counts as weekly. resets_in_seconds is relative.
    const std::string old =
        std::string(kTask) + count_line("2026-12-01T01:00:00Z",
                                        "{\"primary\":{\"used_percent\":5},\"secondary\":{\"used_percent\":33,"
                                        "\"resets_in_seconds\":3600}}");
    parsed = burndot::parse_codex_jsonl(old, "a.jsonl", 0);
    CHECK(parsed.weekly_limit.has_value());
    CHECK_NEAR(parsed.weekly_limit->used_percent, 33, 1e-9);
    CHECK_EQ(parsed.weekly_limit->resets_at_ms, stamp("2026-12-01T02:00:00Z"));

    // Only a 5-hour window: no weekly limit.
    const std::string five_hour =
        std::string(kTask) +
        count_line("2026-12-01T01:00:00Z", "{\"primary\":{\"used_percent\":5,\"window_minutes\":300}}");
    CHECK(!burndot::parse_codex_jsonl(five_hour, "a.jsonl", 0).weekly_limit.has_value());
    // No rate_limits at all (older Codex): none.
    const std::string none = std::string(kTask) +
                             "{\"timestamp\":\"2026-12-01T01:00:00Z\",\"type\":\"event_msg\",\"payload\":{\"type\":"
                             "\"token_count\",\"info\":{\"last_token_usage\":{\"input_tokens\":1}}}}\n";
    CHECK(!burndot::parse_codex_jsonl(none, "a.jsonl", 0).weekly_limit.has_value());
}

TEST(codex_weekly_limit_prefers_a_snapshot_after_the_first_task) {
    // A rollout started from another thread can open with a copy of that thread's last token_count.
    const std::string text = count_line("2026-12-01T05:00:00Z", limits(1, 99, 1796500000)) + kTask +
                             count_line("2026-12-01T04:00:00Z", limits(1, 40, 1796500000));
    const auto parsed = burndot::parse_codex_jsonl(text, "a.jsonl", 0);
    CHECK(parsed.weekly_limit.has_value());
    CHECK_NEAR(parsed.weekly_limit->used_percent, 40, 1e-9);
}

TEST(weekly_limit_text_counts_down_and_says_when_the_window_reset) {
    burndot::LimitSnapshot limit;
    limit.observed_ms = stamp("2026-12-01T00:00:00Z");
    limit.used_percent = 41.4;
    limit.window_minutes = 10080;
    limit.resets_at_ms = stamp("2026-12-03T05:12:00Z");
    const std::int64_t now = stamp("2026-12-01T03:00:30Z");
    CHECK_EQ(burndot::weekly_limit_text(limit, now, "en"), "Weekly limit 41% used · resets in 2d 2h · as of 3h 0m ago");
    CHECK_EQ(burndot::weekly_limit_text(limit, now, "zh"), "周限额已用 41% · 2天2小时后重置 · 3小时0分钟前的数据");
    CHECK_EQ(burndot::weekly_limit_text(limit, limit.resets_at_ms, "en"),
             "Weekly limit has reset since it was last seen");
    CHECK_EQ(burndot::weekly_limit_text(limit, limit.resets_at_ms + 1, "zh"), "上次读到后周限额已重置");
    limit.resets_at_ms = 0;
    CHECK_EQ(burndot::weekly_limit_text(limit, now, "en"), "Weekly limit 41% used · as of 3h 0m ago");

    CHECK_EQ(burndot::duration_text(-5, "en"), "<1m");
    CHECK_EQ(burndot::duration_text(59999, "zh"), "不到1分钟");
    CHECK_EQ(burndot::duration_text(12 * 60000 + 59999, "en"), "12m");
    CHECK_EQ(burndot::duration_text(12 * 60000, "zh"), "12分钟");
    CHECK_EQ(burndot::duration_text(26LL * 3600000, "en"), "1d 2h");
}

TEST(codex_weekly_limit_survives_the_cache_and_the_latest_file_wins) {
    const auto root = std::filesystem::temp_directory_path() / "burndot-codex-limit";
    std::filesystem::remove_all(root);
    const auto day = root / "codex" / "sessions" / "2026" / "12" / "01";
    test::write_file(day / "rollout-a.jsonl",
                     std::string(kTask) + count_line("2026-12-01T01:00:00Z", limits(1, 20, 1796500000)));
    test::write_file(day / "rollout-b.jsonl",
                     std::string(kTask) + count_line("2026-12-01T02:00:00Z", limits(1, 35, 1796500000)));
    burndot::LoadOptions options;
    options.discover.home = (root / "no-home").string();
    options.discover.roots_of(burndot::Source::Codex) = {root / "codex"};
    for (const auto source : {burndot::Source::Claude, burndot::Source::Grok, burndot::Source::Pi, burndot::Source::Dsh,
                              burndot::Source::Antigravity})
        options.discover.set_loaded(source, false);
    options.data_dir = root / "data";
    options.parse_threads = 1;

    const auto first = burndot::load_usage(options);
    CHECK(first.scan.weekly_limits[codex].has_value());
    CHECK_NEAR(first.scan.weekly_limits[codex]->used_percent, 35, 1e-9);
    CHECK(std::filesystem::is_regular_file(options.data_dir / "usage-cache.json"));

    const auto cached = burndot::load_usage(options);
    CHECK(cached.scan.weekly_limits[codex].has_value());
    CHECK_NEAR(cached.scan.weekly_limits[codex]->used_percent, 35, 1e-9);
    CHECK_EQ(cached.scan.weekly_limits[codex]->observed_ms, stamp("2026-12-01T02:00:00Z"));
    CHECK_EQ(cached.scan.weekly_limits[codex]->resets_at_ms, 1796500000LL * 1000);

    // The summary carries it into the JSON output.
    burndot::ReportOptions report_options;
    report_options.timezone = "UTC";
    const auto report = burndot::build_report(cached.records, cached.prices, report_options);
    auto summary =
        burndot::summarize_current(cached.records, cached.prices, report_options, stamp("2026-12-01T03:00:00Z"));
    summary.weekly_limits[codex] = cached.scan.weekly_limits[codex];
    const auto json = burndot::report_to_json(report, &summary, report_options);
    CHECK(json.find("\"codexWeeklyLimit\":{\"usedPercent\":35") != std::string::npos);
    CHECK(json.find("\"resetSinceObserved\":false") != std::string::npos);
    const auto text = burndot::report_to_text(summary, report, "en");
    CHECK(text.find("Codex Weekly limit 35% used") != std::string::npos);
    std::filesystem::remove_all(root);
}

TEST(panel_shows_the_weekly_limit_only_on_a_codex_row_with_logs) {
    burndot::PanelModelInput input;
    burndot::LimitSnapshot limit;
    limit.observed_ms = 1;
    limit.used_percent = 10;
    input.scan.weekly_limits[codex] = limit;
    input.scan.sources[static_cast<int>(burndot::Source::Codex)].status = burndot::SourceStatus::Ok;
    input.scan.sources[static_cast<int>(burndot::Source::Claude)].status = burndot::SourceStatus::Ok;
    auto model = burndot::build_panel_model(input);
    for (const auto& row : model.rows) CHECK_EQ(row.weekly_limit.has_value(), row.source == burndot::Source::Codex);

    input.scan.sources[static_cast<int>(burndot::Source::Codex)].status = burndot::SourceStatus::FolderMissing;
    model = burndot::build_panel_model(input);
    for (const auto& row : model.rows) CHECK(!row.weekly_limit.has_value());
}
