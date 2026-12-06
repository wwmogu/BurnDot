// Antigravity's weekly quota from `agy usage --json` (#234): version gate, reply parsing, and when to run.

#include "test_runner.hpp"

#include "burndot/agy_usage.hpp"
#include "burndot/settings.hpp"
#include "burndot/time.hpp"

#include <filesystem>
#include <string>

namespace {

constexpr std::int64_t kNow = 1796000000LL * 1000;

std::string bucket(const char* id, const char* window, double remaining, bool disabled = false) {
    return std::string("{\"id\":\"") + id + "\",\"name\":\"Weekly Limit Remaining\",\"window\":\"" + window +
           "\",\"remaining_fraction\":" + std::to_string(remaining) +
           ",\"reset_time\":\"2026-12-07T00:00:00Z\",\"disabled\":" + (disabled ? "true" : "false") + "}";
}

std::string envelope(const std::string& groups) {
    return "{\"status\":\"SUCCESS\",\"command\":{\"name\":\"usage\",\"data\":{\"groups\":[" + groups + "]}}}\n";
}

}  // namespace

TEST(agy_version_gate_needs_1_5_22) {
    CHECK(burndot::agy_version_supports_usage("agy 1.5.22\n"));
    CHECK(burndot::agy_version_supports_usage("1.6.0"));
    CHECK(burndot::agy_version_supports_usage("Antigravity CLI version 2.0.1 (abc123)"));
    CHECK(!burndot::agy_version_supports_usage("agy 1.5.21"));
    CHECK(!burndot::agy_version_supports_usage("1.4.99"));
    CHECK(!burndot::agy_version_supports_usage("agy"));
    CHECK(!burndot::agy_version_supports_usage(""));
}

TEST(agy_usage_keeps_the_most_used_enabled_weekly_bucket) {
    const std::string out =
        "checking for updates\n" +
        envelope("{\"name\":\"Gemini models\",\"buckets\":[" + bucket("gemini-weekly", "weekly", 0.66) + "," +
                 bucket("gemini-5h", "5h", 0.01) + "]},{\"name\":\"Claude and GPT models\",\"buckets\":[" +
                 bucket("3p-weekly", "weekly", 0.25) + "]},{\"name\":\"Off\",\"buckets\":[" +
                 bucket("off-weekly", "weekly", 0.0, true) + "]}");
    const auto result = burndot::parse_agy_usage(out, "", kNow);
    CHECK(result.outcome == burndot::AgyUsageOutcome::Ok);
    CHECK(result.weekly.has_value());
    CHECK_NEAR(result.weekly->used_percent, 75, 1e-6);
    CHECK_EQ(result.weekly->observed_ms, kNow);
    std::int64_t reset = 0;
    CHECK(burndot::parse_timestamp_ms("2026-12-07T00:00:00Z", reset));
    CHECK_EQ(result.weekly->resets_at_ms, reset);
    CHECK_EQ(result.weekly->window_minutes, 7 * 24 * 60);
}

TEST(agy_usage_without_a_weekly_bucket_is_ok_and_empty) {
    const auto result =
        burndot::parse_agy_usage(envelope("{\"name\":\"Gemini models\",\"buckets\":[" + bucket("g", "5h", 0.5) + "]}"),
                                 "", kNow);
    CHECK(result.outcome == burndot::AgyUsageOutcome::Ok);
    CHECK(!result.weekly.has_value());
}

TEST(agy_usage_stops_on_a_model_turn_sign_in_or_error) {
    // A reply that shows a model turn is never taken as quota, even with groups in it.
    auto turned = burndot::parse_agy_usage("{\"status\":\"SUCCESS\",\"num_turns\":1}\n" + envelope(""), "", kNow);
    CHECK(turned.outcome == burndot::AgyUsageOutcome::ModelTurn);
    CHECK(!turned.weekly.has_value());
    CHECK(burndot::parse_agy_usage("{\"status\":\"SUCCESS\",\"conversation_id\":\"c1\"}\n", "", kNow).outcome ==
          burndot::AgyUsageOutcome::ModelTurn);
    CHECK(burndot::parse_agy_usage("", "Authentication required. Please visit the URL below", kNow).outcome ==
          burndot::AgyUsageOutcome::SignIn);
    CHECK(burndot::parse_agy_usage("{\"status\":\"ERROR\",\"error\":\"quota service unavailable\"}\n", "", kNow)
              .outcome == burndot::AgyUsageOutcome::Error);
    // Another command's reply is not quota.
    CHECK(burndot::parse_agy_usage(
              "{\"status\":\"SUCCESS\",\"command\":{\"name\":\"help\",\"data\":{\"groups\":[]}}}\n", "", kNow)
              .outcome == burndot::AgyUsageOutcome::Error);
    CHECK(burndot::parse_agy_usage("not json\n{broken", "", kNow).outcome == burndot::AgyUsageOutcome::Error);
}

TEST(quota_probe_runs_at_most_every_15_minutes_or_1_after_refresh) {
    burndot::QuotaProbeState state;
    CHECK(burndot::quota_probe_due(state, kNow, false));
    state.last_start_ms = kNow;
    CHECK(!burndot::quota_probe_due(state, kNow + 14 * 60000, false));
    CHECK(burndot::quota_probe_due(state, kNow + 15 * 60000, false));
    CHECK(!burndot::quota_probe_due(state, kNow + 30000, true));
    CHECK(burndot::quota_probe_due(state, kNow + 60000, true));
    // A clock that went back does not block it.
    CHECK(burndot::quota_probe_due(state, kNow - 1000, false));
    state.running = true;
    CHECK(!burndot::quota_probe_due(state, kNow + 3600000, true));
    state.running = false;
    state.stopped = true;
    CHECK(!burndot::quota_probe_due(state, kNow + 3600000, true));
}

TEST(antigravity_quota_setting_is_off_by_default_and_saved) {
    const auto root = std::filesystem::temp_directory_path() / "burndot-agy-setting";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    CHECK(!burndot::load_settings(root).antigravity_quota);
    burndot::Settings settings;
    settings.antigravity_quota = true;
    std::string error;
    CHECK(burndot::save_settings(root, settings, error));
    CHECK(burndot::load_settings(root).antigravity_quota);
    std::filesystem::remove_all(root);
}
