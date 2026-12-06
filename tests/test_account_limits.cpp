// Weekly limits reported outside the logs (#232), first Claude's from its status line (#233): parsed from the
// status line JSON, kept in account-limits.json, read by the scan and shown like Codex's.

#include "test_runner.hpp"

#include "burndot/account_limits.hpp"
#include "burndot/panel_model.hpp"
#include "burndot/report.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"

#include "fixture_files.hpp"

#include <atomic>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace {

const int claude = burndot::source_index(burndot::Source::Claude);
constexpr std::int64_t kNow = 1796000000LL * 1000;

// A synthetic status line payload with the given rate_limits object.
std::string payload(const std::string& limits) {
    return "{\"session_id\":\"s1\",\"model\":{\"id\":\"claude-x\",\"display_name\":\"X\"},"
           "\"workspace\":{\"current_dir\":\"/home/alice/acme\"},\"rate_limits\":" +
           limits + "}";
}

}  // namespace

TEST(statusline_weekly_limit_reads_seven_day_only) {
    const auto limit = burndot::statusline_weekly_limit(
        payload("{\"five_hour\":{\"used_percentage\":90,\"resets_at\":1796001000},"
                "\"seven_day\":{\"used_percentage\":41.2,\"resets_at\":1796500000}}"),
        kNow);
    CHECK(limit.has_value());
    CHECK_NEAR(limit->used_percent, 41.2, 1e-9);
    CHECK_EQ(limit->resets_at_ms, 1796500000LL * 1000);
    CHECK_EQ(limit->observed_ms, kNow);
    CHECK_EQ(limit->window_minutes, 7 * 24 * 60);

    // Piped through Windows PowerShell 5.1, the input starts with a UTF-8 byte order mark.
    const auto bom = burndot::statusline_weekly_limit(
        "\xEF\xBB\xBF" + payload("{\"seven_day\":{\"used_percentage\":12}}"), kNow);
    CHECK(bom.has_value());
    CHECK_NEAR(bom->used_percent, 12, 1e-9);

    // Only the 5-hour window, no rate_limits (API key), or no percent: nothing.
    CHECK(!burndot::statusline_weekly_limit(payload("{\"five_hour\":{\"used_percentage\":5}}"), kNow));
    CHECK(!burndot::statusline_weekly_limit("{\"session_id\":\"s1\"}", kNow));
    CHECK(!burndot::statusline_weekly_limit(payload("{\"seven_day\":{\"resets_at\":1796500000}}"), kNow));
    CHECK(!burndot::statusline_weekly_limit("not json", kNow));

    // Out of range is clamped; no reset time is kept as unknown.
    const auto over = burndot::statusline_weekly_limit(payload("{\"seven_day\":{\"used_percentage\":130}}"), kNow);
    CHECK(over.has_value());
    CHECK_NEAR(over->used_percent, 100, 1e-9);
    CHECK_EQ(over->resets_at_ms, 0);
}

TEST(account_limits_round_trip_and_skip_bad_entries) {
    burndot::AccountLimits limits;
    burndot::LimitSnapshot limit;
    limit.observed_ms = kNow;
    limit.used_percent = 41.5;
    limit.window_minutes = 10080;
    limit.resets_at_ms = kNow + 3600000;
    limits.weekly[claude] = limit;
    const auto back = burndot::parse_account_limits(burndot::account_limits_to_json(limits));
    CHECK(back.weekly[claude].has_value());
    CHECK(burndot::same_limit(back.weekly[claude], limit));
    CHECK_EQ(back.weekly[claude]->observed_ms, kNow);
    for (int index = 0; index < burndot::kSourceCount; ++index)
        if (index != claude) CHECK(!back.weekly[index].has_value());

    const auto bad = burndot::parse_account_limits(
        "{\"claude\":{\"weekly\":{\"used\":\"x\",\"seen\":1}},\"nobody\":{\"weekly\":{\"seen\":1,\"used\":2}}}");
    for (const auto& weekly : bad.weekly) CHECK(!weekly.has_value());
    CHECK(!burndot::parse_account_limits("[]").weekly[claude]);
}

TEST(save_weekly_limit_rewrites_a_changed_or_stale_value) {
    const auto root = std::filesystem::temp_directory_path() / "burndot-account-limits";
    std::filesystem::remove_all(root);
    burndot::LimitSnapshot limit;
    limit.observed_ms = kNow;
    limit.used_percent = 20;
    limit.resets_at_ms = kNow + 1000;
    std::string error;
    // No data folder: nothing is written.
    CHECK(!burndot::save_weekly_limit({}, burndot::Source::Claude, limit, error));
    CHECK(burndot::read_account_limits({}).weekly[claude] == std::nullopt);

    std::filesystem::create_directories(root);
    CHECK(burndot::save_weekly_limit(root, burndot::Source::Claude, limit, error));
    // The same value later keeps the first time seen.
    auto later = limit;
    later.observed_ms = kNow + 60000;
    CHECK(burndot::save_weekly_limit(root, burndot::Source::Claude, later, error));
    CHECK_EQ(burndot::read_account_limits(root).weekly[claude]->observed_ms, kNow);
    // The same value seen 5 minutes after the saved one is written again, so "as of" stays fresh.
    later.observed_ms = kNow + burndot::kLimitRefreshMs;
    CHECK(burndot::save_weekly_limit(root, burndot::Source::Claude, later, error));
    CHECK_EQ(burndot::read_account_limits(root).weekly[claude]->observed_ms, kNow + burndot::kLimitRefreshMs);
    // A new percent replaces it at once.
    later.observed_ms = kNow + burndot::kLimitRefreshMs + 60000;
    later.used_percent = 25;
    CHECK(burndot::save_weekly_limit(root, burndot::Source::Claude, later, error));
    CHECK_NEAR(burndot::read_account_limits(root).weekly[claude]->used_percent, 25, 1e-9);
    CHECK_EQ(burndot::read_account_limits(root).weekly[claude]->observed_ms, kNow + burndot::kLimitRefreshMs + 60000);
    std::filesystem::remove_all(root);
}

TEST(save_weekly_limit_from_concurrent_writers_keeps_every_source) {
    // #328: writers for different sources at the same time (status lines, the window's probes) each read,
    // change their own source and write the whole file. Without the lock a later write drops another
    // source's new value; with it every round ends with all four values.
    const auto root = std::filesystem::temp_directory_path() / "burndot-account-concurrent";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const burndot::Source sources[] = {burndot::Source::Claude, burndot::Source::Codex, burndot::Source::Antigravity,
                                       burndot::Source::Grok};
    constexpr int kRounds = 20;
    int lost = 0;
    int failed_writes = 0;
    for (int round = 1; round <= kRounds; ++round) {
        std::atomic<int> ready{0};
        std::atomic<int> failed{0};
        std::vector<std::thread> writers;
        for (const auto source : sources) {
            writers.emplace_back([&, source] {
                burndot::LimitSnapshot limit;
                limit.observed_ms = kNow + round;
                limit.used_percent = round;
                limit.resets_at_ms = kNow + 86400000LL;
                ready.fetch_add(1);
                while (ready.load() < 4) std::this_thread::yield();
                std::string error;
                if (!burndot::save_weekly_limit(root, source, limit, error)) failed.fetch_add(1);
            });
        }
        for (auto& writer : writers) writer.join();
        failed_writes += failed.load();
        const auto saved = burndot::read_account_limits(root);
        for (const auto source : sources) {
            const auto& slot = saved.weekly[burndot::source_index(source)];
            if (!slot || slot->used_percent != round) ++lost;
        }
    }
    CHECK_EQ(failed_writes, 0);
    CHECK_EQ(lost, 0);
    std::filesystem::remove_all(root);
}

TEST(read_account_limits_creates_no_lock_file_without_limits) {
    // A data folder that never had a limit stays as it was: reading does not create the lock file.
    const auto root = std::filesystem::temp_directory_path() / "burndot-account-nolock";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    CHECK(!burndot::read_account_limits(root).weekly[claude].has_value());
    CHECK(std::filesystem::is_empty(root));
    std::filesystem::remove_all(root);
}

TEST(scan_reads_the_saved_claude_limit_for_a_loaded_claude) {
    const auto root = std::filesystem::temp_directory_path() / "burndot-account-scan";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "data");
    burndot::LimitSnapshot limit;
    limit.observed_ms = kNow;
    limit.used_percent = 41;
    limit.window_minutes = 10080;
    limit.resets_at_ms = kNow + 2 * 86400000LL + 3 * 3600000LL;
    std::string error;
    CHECK(burndot::save_weekly_limit(root / "data", burndot::Source::Claude, limit, error));

    burndot::LoadOptions options;
    options.discover.home = (root / "no-home").string();
    options.discover.roots_of(burndot::Source::Claude) = {root / "claude"};
    for (const auto source : {burndot::Source::Codex, burndot::Source::Grok, burndot::Source::Pi, burndot::Source::Dsh,
                              burndot::Source::Antigravity})
        options.discover.set_loaded(source, false);
    options.data_dir = root / "data";
    options.use_cache = false;
    options.parse_threads = 1;
    const auto loaded = burndot::load_usage(options);
    CHECK(loaded.scan.weekly_limits[claude].has_value());
    CHECK_NEAR(loaded.scan.weekly_limits[claude]->used_percent, 41, 1e-9);

    burndot::ReportOptions report_options;
    report_options.timezone = "UTC";
    const auto report = burndot::build_report(loaded.records, loaded.prices, report_options);
    auto summary = burndot::summarize_current(loaded.records, loaded.prices, report_options, kNow);
    for (int index = 0; index < burndot::kSourceCount; ++index) summary.weekly_limits[index] = loaded.scan.weekly_limits[index];
    const auto json = burndot::report_to_json(report, &summary, report_options);
    CHECK(json.find("\"claudeWeeklyLimit\":{\"usedPercent\":41") != std::string::npos);
    CHECK(json.find("codexWeeklyLimit") == std::string::npos);
    const auto text = burndot::report_to_text(summary, report, "en");
    CHECK(text.find("Claude Weekly limit 41% used · resets in 2d 3h") != std::string::npos);

    // A scan that leaves Claude out does not report it.
    options.discover.set_loaded(burndot::Source::Claude, false);
    options.discover.set_loaded(burndot::Source::Codex, true);
    options.discover.roots_of(burndot::Source::Codex) = {root / "codex"};
    CHECK(!burndot::load_usage(options).scan.weekly_limits[claude].has_value());
    std::filesystem::remove_all(root);
}

TEST(panel_shows_a_claude_weekly_limit_on_the_claude_row) {
    burndot::PanelModelInput input;
    burndot::LimitSnapshot limit;
    limit.observed_ms = 1;
    limit.used_percent = 10;
    input.scan.weekly_limits[claude] = limit;
    input.scan.sources[claude].status = burndot::SourceStatus::Ok;
    input.scan.sources[burndot::source_index(burndot::Source::Codex)].status = burndot::SourceStatus::Ok;
    const auto model = burndot::build_panel_model(input);
    for (const auto& row : model.rows) CHECK_EQ(row.weekly_limit.has_value(), row.source == burndot::Source::Claude);
}

TEST(statusline_text_shows_percent_and_time_to_reset) {
    burndot::LimitSnapshot limit;
    limit.observed_ms = kNow;
    limit.used_percent = 41.4;
    limit.resets_at_ms = kNow + 2 * 86400000LL + 3 * 3600000LL;
    CHECK_EQ(burndot::statusline_weekly_text(limit, kNow, "en"), "Claude weekly limit 41% used · resets in 2d 3h");
    CHECK_EQ(burndot::statusline_weekly_text(limit, kNow, "zh"), "Claude 周限额已用 41% · 2天3小时后重置");
    limit.resets_at_ms = 0;
    CHECK_EQ(burndot::statusline_weekly_text(limit, kNow, "en"), "Claude weekly limit 41% used");
}
