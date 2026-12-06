// Codex's weekly limit from the official app-server (#235): the request BurnDot writes and the reply.

#include "test_runner.hpp"

#include "burndot/account_limits.hpp"
#include "burndot/codex_rpc.hpp"
#include "burndot/scan.hpp"
#include "burndot/settings.hpp"
#include "burndot/source.hpp"

#include "fixture_files.hpp"

#include <filesystem>
#include <string>

namespace {

constexpr std::int64_t kNow = 1796000000LL * 1000;

}  // namespace

TEST(codex_rpc_request_is_initialize_then_rate_limits_only) {
    const std::string request = burndot::codex_rate_limit_request("0.6.1\"x");
    CHECK(request.find("\"method\":\"initialize\"") != std::string::npos);
    CHECK(request.find("\"method\":\"initialized\"") != std::string::npos);
    CHECK(request.find("\"id\":2,\"method\":\"account/rateLimits/read\"") != std::string::npos);
    CHECK(request.find("\"version\":\"0.6.1\\\"x\"") != std::string::npos);
    int lines = 0;
    for (const char c : request) lines += c == '\n';
    CHECK_EQ(lines, 3);
    CHECK(request.find("consume") == std::string::npos);
}

TEST(codex_rpc_reply_gives_the_weekly_window) {
    const std::string out =
        "{\"id\":1,\"result\":{\"userAgent\":\"codex\"}}\n"
        "{\"method\":\"account/updated\",\"params\":{}}\n"
        "{\"id\":2,\"result\":{\"rateLimits\":{\"primary\":{\"usedPercent\":80,\"windowDurationMins\":300,"
        "\"resetsAt\":1796001000},\"secondary\":{\"usedPercent\":33.5,\"windowDurationMins\":10079,"
        "\"resetsAt\":1796500000},\"planType\":\"pro\"}}}\n";
    const auto result = burndot::parse_codex_rate_limits(out, kNow);
    CHECK(result.outcome == burndot::CodexRpcOutcome::Ok);
    CHECK(result.weekly.has_value());
    CHECK_NEAR(result.weekly->used_percent, 33.5, 1e-9);
    CHECK_EQ(result.weekly->resets_at_ms, 1796500000LL * 1000);
    CHECK_EQ(result.weekly->observed_ms, kNow);
}

TEST(codex_rpc_reply_with_the_weekly_window_in_primary) {
    // The shape a current Codex (0.172) sends: the weekly window as primary, secondary null, an integer
    // percent, and more fields around it (synthetic values).
    const std::string out =
        "{\"id\":2,\"result\":{\"ordinaryUsageAllowed\":true,\"rateLimits\":{\"limitId\":\"codex\",\"limitName\":null,"
        "\"primary\":{\"usedPercent\":37,\"windowDurationMins\":10080,\"resetsAt\":1796888539},\"secondary\":null,"
        "\"credits\":{\"hasCredits\":false,\"unlimited\":false,\"balance\":\"0\"},\"individualLimit\":null,"
        "\"planType\":\"plus\"},\"rateLimitsByLimitId\":{},\"accountId\":\"acme\"}}\n";
    const auto result = burndot::parse_codex_rate_limits(out, kNow);
    CHECK(result.outcome == burndot::CodexRpcOutcome::Ok);
    CHECK(result.weekly.has_value());
    CHECK_NEAR(result.weekly->used_percent, 37, 1e-9);
    CHECK_EQ(result.weekly->resets_at_ms, 1796888539LL * 1000);
}

TEST(codex_rpc_pending_error_and_no_weekly) {
    CHECK(burndot::parse_codex_rate_limits("{\"id\":1,\"result\":{}}\n", kNow).outcome ==
          burndot::CodexRpcOutcome::Pending);
    // A reply line cut off mid-way is still pending.
    CHECK(burndot::parse_codex_rate_limits("{\"id\":2,\"result\":{\"rateLi", kNow).outcome ==
          burndot::CodexRpcOutcome::Pending);
    CHECK(burndot::parse_codex_rate_limits("{\"id\":2,\"error\":{\"code\":-32600,\"message\":\"not signed in\"}}\n",
                                           kNow)
              .outcome == burndot::CodexRpcOutcome::Error);
    // "error":null next to a result is not an error.
    CHECK(burndot::parse_codex_rate_limits("{\"id\":2,\"error\":null,\"result\":{\"rateLimits\":{}}}\n", kNow).outcome ==
          burndot::CodexRpcOutcome::Ok);
    const auto five_hour = burndot::parse_codex_rate_limits(
        "{\"id\":2,\"result\":{\"rateLimits\":{\"primary\":{\"usedPercent\":5,\"windowDurationMins\":300}}}}\n", kNow);
    CHECK(five_hour.outcome == burndot::CodexRpcOutcome::Ok);
    CHECK(!five_hour.weekly.has_value());
}

TEST(scan_keeps_the_newer_of_the_live_and_the_logged_codex_limit) {
    const auto root = std::filesystem::temp_directory_path() / "burndot-codex-live";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "data");
    const auto day = root / "codex" / "sessions" / "2026" / "12" / "01";
    // A rollout logged at 2026-12-01T02:00Z with 35% used.
    test::write_file(day / "rollout-a.jsonl",
                     "{\"timestamp\":\"2026-12-01T00:00:00Z\",\"type\":\"event_msg\",\"payload\":{\"type\":"
                     "\"task_started\"}}\n"
                     "{\"timestamp\":\"2026-12-01T02:00:00Z\",\"type\":\"event_msg\",\"payload\":{\"type\":"
                     "\"token_count\",\"info\":{\"last_token_usage\":{\"input_tokens\":10,\"output_tokens\":2}},"
                     "\"rate_limits\":{\"secondary\":{\"used_percent\":35,\"window_minutes\":10080,"
                     "\"resets_at\":1796500000}}}}\n");
    burndot::LoadOptions options;
    options.discover.home = (root / "no-home").string();
    options.discover.roots_of(burndot::Source::Codex) = {root / "codex"};
    for (const auto source : {burndot::Source::Claude, burndot::Source::Grok, burndot::Source::Pi, burndot::Source::Dsh,
                              burndot::Source::Antigravity})
        options.discover.set_loaded(source, false);
    options.data_dir = root / "data";
    options.use_cache = false;
    options.parse_threads = 1;
    const int codex = burndot::source_index(burndot::Source::Codex);

    burndot::LimitSnapshot live;
    live.observed_ms = 1796200000LL * 1000;  // 2026-12-02, after the rollout
    live.used_percent = 50;
    std::string error;
    CHECK(burndot::save_weekly_limit(options.data_dir, burndot::Source::Codex, live, error));
    auto loaded = burndot::load_usage(options);
    CHECK(loaded.scan.weekly_limits[codex].has_value());
    CHECK_NEAR(loaded.scan.weekly_limits[codex]->used_percent, 50, 1e-9);

    live.observed_ms = 1700000000LL * 1000;  // earlier than the rollout
    live.used_percent = 10;
    CHECK(burndot::save_weekly_limit(options.data_dir, burndot::Source::Codex, live, error));
    loaded = burndot::load_usage(options);
    CHECK(loaded.scan.weekly_limits[codex].has_value());
    CHECK_NEAR(loaded.scan.weekly_limits[codex]->used_percent, 35, 1e-9);
    std::filesystem::remove_all(root);
}

TEST(codex_quota_setting_is_off_by_default_and_saved) {
    const auto root = std::filesystem::temp_directory_path() / "burndot-codex-setting";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    CHECK(!burndot::load_settings(root).codex_quota);
    burndot::Settings settings;
    settings.codex_quota = true;
    std::string error;
    CHECK(burndot::save_settings(root, settings, error));
    CHECK(burndot::load_settings(root).codex_quota);
    CHECK(!burndot::load_settings(root).antigravity_quota);
    std::filesystem::remove_all(root);
}
