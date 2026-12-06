// Claude's weekly limit from the user's own Claude Code (#322): the control requests BurnDot writes and
// reading the get_usage answer. Reply shapes follow a real Claude Code 2.1.332 answer, with synthetic values.

#include "test_runner.hpp"

#include "burndot/claude_usage.hpp"
#include "burndot/settings.hpp"

#include <filesystem>
#include <string>

namespace {

constexpr std::int64_t kNow = 1796000000LL * 1000;

std::string answer(const std::string& usage) {
    return "{\"type\":\"control_response\",\"response\":{\"subtype\":\"success\",\"request_id\":\"burndot-usage\","
           "\"response\":" +
           usage + "}}\n";
}

}  // namespace

TEST(claude_usage_request_is_initialize_then_get_usage_only) {
    const std::string request = burndot::claude_usage_request();
    CHECK(request.find("\"subtype\":\"initialize\"") != std::string::npos);
    CHECK(request.find("\"subtype\":\"get_usage\",\"skip_behaviors\":true") != std::string::npos);
    CHECK(request.find("\"request_id\":\"burndot-usage\"") != std::string::npos);
    int lines = 0;
    for (const char c : request) lines += c == '\n';
    CHECK_EQ(lines, 2);
    // Never a user message: that would be a billed model turn.
    CHECK(request.find("\"type\":\"user\"") == std::string::npos);
    CHECK(request.find("{\"type\":\"control_request\"") == 0);
}

TEST(claude_usage_arguments_keep_claude_code_quiet) {
    const std::wstring arguments = burndot::kClaudeUsageArguments;
    for (const wchar_t* flag : {L"-p ", L"--input-format stream-json", L"--output-format stream-json", L"--verbose",
                                L"--no-session-persistence", L"--strict-mcp-config", L"--setting-sources project"})
        CHECK(arguments.find(flag) != std::wstring::npos);
    // --bare skips Claude Code's own login, so there would be no plan limits.
    CHECK(arguments.find(L"--bare") == std::wstring::npos);
}

TEST(claude_usage_reads_the_weekly_all_row) {
    const std::string out =
        "{\"type\":\"control_response\",\"response\":{\"subtype\":\"success\",\"request_id\":\"burndot-init\","
        "\"response\":{\"commands\":[]}}}\n" +
        answer(
            "{\"session\":{\"total_cost_usd\":0,\"model_usage\":{}},\"subscription_type\":\"max\","
            "\"rate_limits_available\":true,\"rate_limits\":{\"five_hour\":null,\"seven_day\":{\"utilization\":40,"
            "\"utilization_precise\":40.1,\"resets_at\":\"2026-12-06T15:00:00.298975+00:00\"},\"limits\":["
            "{\"kind\":\"weekly_scoped\",\"group\":\"weekly\",\"percent\":70,\"percent_precise\":69.1,"
            "\"resets_at\":\"2026-12-06T15:00:00.299179+00:00\",\"scope\":{\"model\":{\"display_name\":\"X\"}}},"
            "{\"kind\":\"weekly_all\",\"group\":\"weekly\",\"percent\":53,\"percent_precise\":52.3,"
            "\"resets_at\":\"2026-12-06T15:00:00.298975+00:00\",\"scope\":null}]},\"behaviors\":null}");
    const auto result = burndot::parse_claude_usage(out, kNow);
    CHECK(result.outcome == burndot::ClaudeUsageOutcome::Ok);
    CHECK(result.weekly.has_value());
    CHECK_NEAR(result.weekly->used_percent, 52.3, 1e-9);
    // 2026-12-06T15:00:00.298Z
    CHECK_EQ(result.weekly->resets_at_ms, 1796569200298LL);
    CHECK_EQ(result.weekly->window_minutes, 7 * 24 * 60);
    CHECK_EQ(result.weekly->observed_ms, kNow);
}

TEST(claude_usage_falls_back_to_seven_day) {
    const auto result = burndot::parse_claude_usage(
        answer("{\"rate_limits_available\":true,\"rate_limits\":{\"seven_day\":{\"utilization\":120,"
               "\"resets_at\":1796569200}}}"),
        kNow);
    CHECK(result.outcome == burndot::ClaudeUsageOutcome::Ok);
    CHECK(result.weekly.has_value());
    CHECK_NEAR(result.weekly->used_percent, 100, 1e-9);
    CHECK_EQ(result.weekly->resets_at_ms, 1796569200LL * 1000);
    // No weekly window at all: answered, nothing to save.
    const auto none = burndot::parse_claude_usage(
        answer(
            "{\"rate_limits_available\":true,\"rate_limits\":{\"five_hour\":{\"utilization\":5},\"seven_day\":null}}"),
        kNow);
    CHECK(none.outcome == burndot::ClaudeUsageOutcome::Ok);
    CHECK(!none.weekly.has_value());
}

TEST(claude_usage_pending_unavailable_error_and_model_turn) {
    using burndot::ClaudeUsageOutcome;
    CHECK(burndot::parse_claude_usage("", kNow).outcome == ClaudeUsageOutcome::Pending);
    CHECK(burndot::parse_claude_usage("{\"type\":\"system\",\"subtype\":\"hook_started\"}\n", kNow).outcome ==
          ClaudeUsageOutcome::Pending);
    // A line cut off mid-way is still pending.
    CHECK(
        burndot::parse_claude_usage("{\"type\":\"control_response\",\"response\":{\"subtype\":\"succ", kNow).outcome ==
        ClaudeUsageOutcome::Pending);
    // An API key or a cloud provider: no plan limits.
    CHECK(burndot::parse_claude_usage(answer("{\"subscription_type\":null,\"rate_limits_available\":false,"
                                             "\"rate_limits\":null}"),
                                      kNow)
              .outcome == ClaudeUsageOutcome::Unavailable);
    // A Claude Code without get_usage answers with an error.
    CHECK(burndot::parse_claude_usage("{\"type\":\"control_response\",\"response\":{\"subtype\":\"error\","
                                      "\"request_id\":\"burndot-usage\",\"error\":\"Unsupported control request\"}}\n",
                                      kNow)
              .outcome == ClaudeUsageOutcome::Error);
    // An error for initialize alone does not end the read.
    CHECK(burndot::parse_claude_usage("{\"type\":\"control_response\",\"response\":{\"subtype\":\"error\","
                                      "\"request_id\":\"burndot-init\",\"error\":\"x\"}}\n",
                                      kNow)
              .outcome == ClaudeUsageOutcome::Pending);
    CHECK(burndot::parse_claude_usage("{\"type\":\"result\",\"subtype\":\"success\",\"total_cost_usd\":0.01}\n", kNow)
              .outcome == ClaudeUsageOutcome::ModelTurn);
    CHECK(burndot::parse_claude_usage("{\"type\":\"assistant\",\"message\":{}}\n", kNow).outcome ==
          ClaudeUsageOutcome::ModelTurn);
}

TEST(claude_quota_setting_is_off_by_default_and_saved) {
    const auto root = std::filesystem::temp_directory_path() / "burndot-claude-setting";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    CHECK(!burndot::load_settings(root).claude_quota);
    burndot::Settings settings;
    settings.claude_quota = true;
    std::string error;
    CHECK(burndot::save_settings(root, settings, error));
    CHECK(burndot::load_settings(root).claude_quota);
    CHECK(!burndot::load_settings(root).codex_quota);
    std::filesystem::remove_all(root);
}
