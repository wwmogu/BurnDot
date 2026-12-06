#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "fixture_files.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace {

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

std::int64_t stamp(const char* text) {
    std::int64_t ms = 0;
    CHECK(burndot::parse_timestamp_ms(text, ms));
    return ms;
}

// A title slot, the header, a user prompt, an assistant turn with orchestration and a 1h cache write, a tool
// result, a task result carrying the subagent's usage (not counted), a model_usage entry, an assistant turn
// without usage, and an aborted turn with zero usage.
const char* kSession =
    R"({"type":"title","title":"                "})"
    "\n"
    R"({"type":"session","version":3,"id":"s-1","timestamp":"2026-11-20T01:00:00.000Z","cwd":"/home/alice/acme"})"
    "\n"
    R"({"type":"message","id":"u1","parentId":null,"timestamp":"2026-11-20T01:00:01.000Z","message":{"role":"user","content":"show \"usage\": of the disk"}})"
    "\n"
    R"({"type":"message","id":"a1","parentId":"u1","timestamp":"2026-11-20T01:00:05.000Z","message":{"role":"assistant","provider":"anthropic","api":"anthropic-messages","model":"claude-sonnet-4-5","usage":{"input":100,"output":50,"cacheRead":400,"cacheWrite":60,"totalTokens":625,"reasoningTokens":20,"cttl":{"ephemeral5m":20,"ephemeral1h":40},"orchestration":{"input":5,"output":5,"cacheRead":5},"cost":{"input":0.0003,"output":0.00075,"cacheRead":0.00012,"cacheWrite":0.0002,"total":0.00137}},"timestamp":1795654805000}})"
    "\n"
    R"({"type":"message","id":"t1","parentId":"a1","timestamp":"2026-11-20T01:00:06.000Z","message":{"role":"toolResult","toolName":"bash","content":[{"type":"text","text":"{\"usage\": 3}"}]}})"
    "\n"
    R"({"type":"message","id":"t2","parentId":"t1","timestamp":"2026-11-20T01:00:07.000Z","message":{"role":"toolResult","toolName":"task","details":{"usage":{"input":9000,"output":9000,"cacheRead":0,"cacheWrite":0,"totalTokens":18000}}}})"
    "\n"
    R"({"type":"model_usage","id":"m1","parentId":"a1","timestamp":"2026-11-20T01:00:08.000Z","purpose":"title","provider":"openai","api":"openai-responses","model":"gpt-5-mini","usage":{"input":30,"output":10,"cacheRead":0,"cacheWrite":0,"totalTokens":40,"cost":{"total":0.0001}}})"
    "\n"
    R"({"type":"message","id":"a2","parentId":"t2","timestamp":"2026-11-20T01:00:09.000Z","message":{"role":"assistant","model":"claude-sonnet-4-5","content":[]}})"
    "\n"
    R"({"type":"message","id":"a3","parentId":"a2","timestamp":"2026-11-20T01:00:10.000Z","message":{"role":"assistant","model":"claude-sonnet-4-5","stopReason":"aborted","usage":{"input":0,"output":0,"cacheRead":0,"cacheWrite":0,"totalTokens":0,"cost":{"total":0}}}})"
    "\n";

// A reset fork of s-1: copies a1 with the same id and timestamp but a zeroed cost, then its own turn.
const char* kFork =
    R"({"type":"session","version":3,"id":"s-2","timestamp":"2026-11-20T02:00:00.000Z","cwd":"/home/alice/acme","parentSession":"s-1","inheritedThroughEntryId":"a1"})"
    "\n"
    R"({"type":"message","id":"a1","parentId":null,"timestamp":"2026-11-20T01:00:05.000Z","message":{"role":"assistant","model":"claude-sonnet-4-5","usage":{"input":100,"output":50,"cacheRead":400,"cacheWrite":60,"totalTokens":625,"orchestration":{"input":5,"output":5,"cacheRead":5},"cost":{"total":0}}}})"
    "\n"
    R"({"type":"message","id":"b1","parentId":"a1","timestamp":"2026-11-20T02:00:05.000Z","message":{"role":"assistant","model":"gpt-5","usage":{"input":7,"output":3,"cacheRead":0,"cacheWrite":0,"totalTokens":10}}})"
    "\n";

const char* kSubagent =
    R"({"type":"session","version":3,"id":"s-1.sub","timestamp":"2026-11-20T01:00:06.000Z","cwd":"/home/alice/acme","parentSession":"s-1"})"
    "\n"
    R"({"type":"message","id":"x1","parentId":null,"timestamp":"2026-11-20T01:00:06.500Z","message":{"role":"assistant","model":"claude-haiku-4-5","usage":{"input":11,"output":4,"cacheRead":0,"cacheWrite":0,"totalTokens":15}}})"
    "\n";

std::vector<burndot::UsageRecord> read_all(const burndot::DiscoverResult& found) {
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        auto parsed = burndot::parse_log_file(file);
        CHECK(parsed.warnings.empty());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    return rows;
}

burndot::DiscoverOptions omp_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Omp);
    return options;
}

}  // namespace

TEST(omp_counts_assistant_turns_and_model_usage_entries) {
    const auto result = burndot::parse_omp_jsonl(kSession, "--home-alice-acme--", "/home/alice/s.jsonl", 7);
    CHECK(result.warnings.empty());
    CHECK_EQ(result.records.size(), 2u);
    if (result.records.size() != 2u) return;
    const auto& turn = result.records[0];
    CHECK(turn.source == burndot::Source::Omp);
    CHECK_EQ(turn.project, "acme");
    CHECK_EQ(turn.session_id, "s-1");
    CHECK_EQ(turn.model, "claude-sonnet-4-5");
    CHECK_EQ(turn.timestamp_ms, stamp("2026-11-20T01:00:05Z"));
    // Orchestration tokens join their buckets, so nothing is left unexplained.
    CHECK_EQ(turn.input_tokens, 105);
    CHECK_EQ(turn.output_tokens, 55);
    CHECK_EQ(turn.cache_read_tokens, 405);
    CHECK_EQ(turn.cache_creation_tokens, 60);
    CHECK_EQ(turn.cache_creation_1h_tokens, 40);
    CHECK_EQ(turn.reasoning_tokens, 20);
    CHECK_EQ(turn.unexplained_tokens, 0);
    CHECK(turn.stored_cost_usd.has_value());
    CHECK(*turn.stored_cost_usd > 0.00136 && *turn.stored_cost_usd < 0.00138);
    const auto& side = result.records[1];
    CHECK_EQ(side.model, "gpt-5-mini");
    CHECK_EQ(side.input_tokens, 30);
    CHECK_EQ(side.output_tokens, 10);
    CHECK_EQ(side.timestamp_ms, stamp("2026-11-20T01:00:08Z"));
}

TEST(omp_keeps_unknown_totals_and_reports_bad_counts) {
    const std::string text =
        R"({"type":"message","id":"a","timestamp":"2026-11-20T01:00:00Z","message":{"role":"assistant","usage":{"input":1,"output":1,"totalTokens":12}}})"
        "\n"
        R"({"type":"message","id":"b","timestamp":"2026-11-20T01:00:01Z","message":{"role":"assistant","usage":{"input":1.5,"output":1}}})"
        "\n"
        R"({"type":"message","id":"c","message":{"role":"assistant","usage":{"input":2,"output":)";
    const auto result = burndot::parse_omp_jsonl(text, "--home-alice-acme--", "/home/alice/s.jsonl", 9);
    // No header: the folder name stays the project, a missing model is "unknown".
    CHECK_EQ(result.records.size(), 1u);
    if (!result.records.empty()) {
        CHECK_EQ(result.records[0].project, "--home-alice-acme--");
        CHECK_EQ(result.records[0].model, "unknown");
        CHECK_EQ(result.records[0].unexplained_tokens, 10);
    }
    CHECK_EQ(result.warnings.size(), 2u);
    if (result.warnings.size() == 2u) {
        CHECK(result.warnings[0].kind == burndot::WarningKind::Skipped);
        CHECK(result.warnings[1].kind == burndot::WarningKind::Skipped);
    }
}

TEST(omp_discovery_reads_profiles_and_subagents_and_counts_fork_copies_once) {
    const auto home = scratch("omp-home");
    const auto sessions = home / ".omp" / "agent" / "sessions" / "--home-alice-acme--";
    test::write_file(sessions / "2026-11-20T01-00-00_s-1.jsonl", kSession);
    test::write_file(sessions / "2026-11-20T01-00-00_s-1" / "sub.jsonl", kSubagent);
    test::write_file(sessions / "2026-11-20T02-00-00_s-2.jsonl", kFork);
    test::write_file(sessions / ".omp-gc-compress-1" / "2026-11-20T01-00-00_s-1.jsonl", kSession);
    test::write_file(sessions / "notes.md", "{}");
    test::write_file(home / ".omp" / "agent" / "settings.json", "{}");
    test::write_file(home / ".omp" / "profiles" / "work" / "agent" / "sessions" / "--home-alice--" / "p.jsonl",
                     kSubagent);

    auto options = omp_only(home);
    auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 4u);
    auto rows = read_all(found);
    // s-1: 2, sub: 1, fork: 2 (a1 copy + b1), profile: 1.
    CHECK_EQ(rows.size(), 6u);
    rows = burndot::dedup_omp(std::move(rows));
    // The fork's a1 copy and the profile's copy of x1 are the same calls.
    CHECK_EQ(rows.size(), 4u);
    std::int64_t input = 0;
    for (const auto& row : rows) {
        input += row.input_tokens;
        // The copy kept is the one that still has its cost.
        if (row.model == "claude-sonnet-4-5") CHECK(row.stored_cost_usd.value_or(0) > 0);
    }
    CHECK_EQ(input, 105 + 30 + 11 + 7);

    // PI_CONFIG_DIR renames .omp under the home folder; XDG_DATA_HOME adds <xdg>/omp/sessions.
    test::write_file(home / "cfg" / "agent" / "sessions" / "p" / "a.jsonl", kSubagent);
    test::write_file(home / "xdg" / "omp" / "sessions" / "p" / "b.jsonl", kFork);
    options.env_of(burndot::Source::Omp, 0) = "/cfg";
    options.env_of(burndot::Source::Omp, 1) = burndot::path_to_utf8(home / "xdg");
    found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 2u);
    std::filesystem::remove_all(home);
}
