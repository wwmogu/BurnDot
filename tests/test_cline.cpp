#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include <filesystem>
#include <fstream>
#include <string>

namespace {

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

void write_file(const std::filesystem::path& path, const std::string& body) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << body;
}

constexpr const char* kTask =
    R"([{"ts":1795654790000,"type":"say","say":"text","text":"synthetic"},)"
    R"({"ts":1795654800000,"type":"say","say":"api_req_started","modelInfo":{"modelId":"claude-sonnet-4-5"},)"
    R"("text":"{\"request\":\"synthetic\",\"tokensIn\":100,\"tokensOut\":25,\"cacheWrites\":20,\"cacheReads\":10,)"
    R"(\"cost\":0.002}"},)"
    // Roo Code over an OpenAI-style API: the input count includes the cache.
    R"({"ts":1795654801000,"type":"say","say":"api_req_started","modelInfo":{"modelId":"gpt-5"},)"
    R"("text":"{\"tokensIn\":1000,\"tokensOut\":40,\"cacheWrites\":0,\"cacheReads\":800,\"apiProtocol\":\"openai\"}"},)"
    // No model recorded (older versions): flagged as unknown.
    R"({"ts":1795654802000,"type":"say","say":"api_req_started",)"
    R"("text":"{\"tokensIn\":7,\"tokensOut\":3,\"cacheWrites\":0,\"cacheReads\":0}"},)"
    // Still running, partial, and rollups: not counted.
    R"({"ts":1795654803000,"type":"say","say":"api_req_started","text":"{\"request\":\"synthetic\"}"},)"
    R"({"ts":1795654804000,"type":"say","say":"api_req_started","partial":true,)"
    R"("text":"{\"tokensIn\":5,\"tokensOut\":5,\"cacheWrites\":0,\"cacheReads\":0}"},)"
    R"({"ts":1795654805000,"type":"say","say":"deleted_api_reqs",)"
    R"("text":"{\"tokensIn\":8,\"tokensOut\":2,\"cacheWrites\":1,\"cacheReads\":1}"},)"
    R"({"ts":1795654806000,"type":"say","say":"subagent_usage","text":"[{\"tokensIn\":3,\"tokensOut\":4}]"}])";

constexpr const char* kCliSession =
    R"({"messages":[{"role":"user","content":"synthetic","ts":1795654800000},)"
    R"({"role":"assistant","ts":1795654810000,"modelInfo":{"id":"claude-sonnet-4-5","provider":"anthropic"},)"
    R"("metrics":{"inputTokens":130,"outputTokens":25,"cacheReadTokens":10,"cacheWriteTokens":20,"cost":0.003}},)"
    R"({"role":"assistant","timestamp":"2026-11-20T01:00:20Z","modelInfo":{"id":"unknown"},)"
    R"("metrics":{"inputTokens":5,"outputTokens":1,"cacheReadTokens":0,"cacheWriteTokens":0}}]})";

}  // namespace

TEST(cline_reads_finished_requests_from_a_task) {
    const auto parsed = burndot::parse_cline_file(kTask, "1795654790000", "/home/alice/tasks/1/ui_messages.json", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 3u);
    const auto& first = parsed.records[0];
    CHECK(first.source == burndot::Source::Cline);
    CHECK_EQ(first.session_id, "1795654790000");
    CHECK_EQ(first.model, "claude-sonnet-4-5");
    CHECK_EQ(first.timestamp_ms, 1795654800000);
    CHECK_EQ(first.input_tokens, 100);
    CHECK_EQ(first.output_tokens, 25);
    CHECK_EQ(first.cache_creation_tokens, 20);
    CHECK_EQ(first.cache_read_tokens, 10);
    CHECK(first.stored_cost_usd.has_value());
    CHECK(*first.stored_cost_usd == 0.002);
    CHECK_EQ(first.dedup_key, "cline:task:1795654790000:1795654800000");
    CHECK_EQ(parsed.records[1].input_tokens, 200);
    CHECK_EQ(parsed.records[1].cache_read_tokens, 800);
    CHECK(!parsed.records[1].stored_cost_usd.has_value());
    CHECK_EQ(parsed.records[2].model, "unknown");
}

TEST(cline_cli_input_includes_the_cache) {
    const auto parsed = burndot::parse_cline_file(kCliSession, "s1", "/home/alice/sessions/s1/s1.messages.json", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 2u);
    CHECK_EQ(parsed.records[0].input_tokens, 100);
    CHECK_EQ(parsed.records[0].cache_read_tokens, 10);
    CHECK_EQ(parsed.records[0].cache_creation_tokens, 20);
    CHECK_EQ(parsed.records[0].timestamp_ms, 1795654810000);
    CHECK_EQ(parsed.records[0].dedup_key, "cline:cli:s1:1795654810000");
    std::int64_t stamp = 0;
    CHECK(burndot::parse_timestamp_ms("2026-11-20T01:00:20Z", stamp));
    CHECK_EQ(parsed.records[1].timestamp_ms, stamp);
    CHECK_EQ(parsed.records[1].model, "unknown");

    // An input smaller than its cache counts is not split into negative input.
    const auto odd = burndot::parse_cline_file(
        R"({"messages":[{"role":"assistant","ts":5,"metrics":{"inputTokens":5,"outputTokens":1,"cacheReadTokens":9,)"
        R"("cacheWriteTokens":0}}]})",
        "s2", "/home/alice/sessions/s2/s2.messages.json", 7);
    CHECK_EQ(odd.records.size(), 1u);
    CHECK_EQ(odd.records[0].input_tokens, 5);
    CHECK_EQ(odd.records[0].cache_read_tokens, 9);
    CHECK_EQ(odd.warnings.size(), 1u);
    CHECK(odd.warnings[0].kind == burndot::WarningKind::Info);
}

TEST(cline_splits_the_cache_out_of_an_openai_style_providers_input) {
    const auto parsed = burndot::parse_cline_file(
        // OpenRouter reports the prompt with its cached part inside.
        R"([{"ts":1,"type":"say","say":"api_req_started","modelInfo":{"modelId":"anthropic/claude-sonnet-4.5",)"
        R"("providerId":"openrouter"},"text":"{\"tokensIn\":1000,\"tokensOut\":5,\"cacheWrites\":100,)"
        R"(\"cacheReads\":700}"},)"
        // Claude on Bedrock and Anthropic's API report input without it.
        R"({"ts":2,"type":"say","say":"api_req_started","modelInfo":{"modelId":"anthropic.claude-sonnet-4-5",)"
        R"("providerId":"bedrock"},"text":"{\"tokensIn\":40,\"tokensOut\":5,\"cacheWrites\":0,\"cacheReads\":700}"},)"
        R"({"ts":3,"type":"say","say":"api_req_started","modelInfo":{"modelId":"claude-sonnet-4-5",)"
        R"("providerId":"anthropic"},"text":"{\"tokensIn\":40,\"tokensOut\":5,\"cacheWrites\":0,\"cacheReads\":700}"},)"
        // Gemini on Vertex is OpenAI-style.
        R"({"ts":4,"type":"say","say":"api_req_started","modelInfo":{"modelId":"gemini-2.5-pro",)"
        R"("providerId":"vertex"},"text":"{\"tokensIn\":900,\"tokensOut\":5,\"cacheWrites\":0,\"cacheReads\":700}"}])",
        "t", "/home/alice/tasks/t/ui_messages.json", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 4u);
    CHECK_EQ(parsed.records[0].input_tokens, 200);
    CHECK_EQ(parsed.records[1].input_tokens, 40);
    CHECK_EQ(parsed.records[2].input_tokens, 40);
    CHECK_EQ(parsed.records[3].input_tokens, 200);
}

TEST(cline_skips_bad_counts_and_torn_files) {
    const auto bad = burndot::parse_cline_file(
        R"([{"ts":5,"type":"say","say":"api_req_started","text":"{\"tokensIn\":1.5,\"tokensOut\":1}"}])", "t",
        "/home/alice/tasks/t/ui_messages.json", 7);
    CHECK(bad.records.empty());
    CHECK_EQ(bad.warnings.size(), 1u);
    const auto torn = burndot::parse_cline_file(R"([{"ts":5,"type")", "t", "/home/alice/tasks/t/ui_messages.json", 7);
    CHECK(torn.unread);
    const auto cli = burndot::parse_cline_file(R"({"messages":)", "s", "/home/alice/sessions/s/s.messages.json", 7);
    CHECK(cli.unread);
}

TEST(cline_discovery_reads_task_and_session_layouts_only) {
    const auto home = scratch("cline-home");
    const auto storage = home / ".config" / "Code" / "User" / "globalStorage";
    const auto task = storage / "saoudrizwan.claude-dev" / "tasks" / "1795654790000";
    write_file(task / "ui_messages.json", kTask);
    write_file(task / "api_conversation_history.json", "[]");
    write_file(task / "task_metadata.json", "{}");
    write_file(storage / "rooveterinaryinc.roo-cline" / "tasks" / "r1" / "ui_messages.json", kTask);
    write_file(home / ".cline" / "data" / "sessions" / "s1" / "s1.messages.json", kCliSession);
    write_file(home / ".cline" / "data" / "sessions" / "s1" / "other.messages.json", kCliSession);
    write_file(home / ".cline" / "data" / "tasks" / "t1" / "ui_messages.json", kTask);
    write_file(home / ".cline" / "data" / "settings" / "cline_mcp_settings.json", "{}");

    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Cline);
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 4u);
    for (const auto& file : found.files) {
        CHECK(file.source == burndot::Source::Cline);
        CHECK(burndot::parse_log_file(file).warnings.empty());
    }

    // CLINE_DATA_DIR replaces the defaults; the same task through two roots counts once.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Cline, 0) = burndot::path_to_utf8(storage / "saoudrizwan.claude-dev") + "," +
                                               burndot::path_to_utf8(storage / "saoudrizwan.claude-dev");
    const auto twice = burndot::discover_logs(custom);
    CHECK_EQ(twice.files.size(), 2u);
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : twice.files) {
        auto parsed = burndot::parse_log_file(file);
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    CHECK_EQ(rows.size(), 6u);
    CHECK_EQ(burndot::dedup_cline(std::move(rows)).size(), 3u);

    // On Windows the editor storage sits under the roaming application data folder.
    const auto roaming_home = scratch("cline-roaming");
    const auto roaming = roaming_home / "Roaming";
    write_file(
        roaming / "Cursor" / "User" / "globalStorage" / "saoudrizwan.claude-dev" / "tasks" / "w1" / "ui_messages.json",
        kTask);
    write_file(roaming / "Cursor" / "User" / "settings.json", "{}");
    burndot::DiscoverOptions windows = options;
    windows.home = roaming_home;
    windows.roaming = roaming;
    const auto found_roaming = burndot::discover_logs(windows);
    CHECK_EQ(found_roaming.files.size(), 1u);
    if (!found_roaming.files.empty()) CHECK_EQ(found_roaming.files[0].session_id, "w1");
    // CLINE_DATA_DIR still replaces every default, the roaming one too.
    windows.env_of(burndot::Source::Cline, 0) = burndot::path_to_utf8(roaming_home / "elsewhere");
    CHECK(burndot::discover_logs(windows).files.empty());
    std::filesystem::remove_all(roaming_home);
    std::filesystem::remove_all(home);
}
