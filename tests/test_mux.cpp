#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/source.hpp"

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

// A prompt, then one reply with its own usage (cache read and write inside input, reasoning inside output) and
// one tool that called a model of its own.
constexpr const char* kChat =
    R"({"id":"u1","role":"user","parts":[{"type":"text","text":"hello"}],"metadata":{"historySequence":1}})"
    "\n"
    R"({"id":"a1","role":"assistant","parts":[{"type":"text","text":"hi"}],"metadata":{"historySequence":2,)"
    R"("timestamp":1796200000000,"model":"anthropic:claude-sonnet-4-5",)"
    R"("usage":{"inputTokens":1500,"outputTokens":300,"totalTokens":1800,"reasoningTokens":100,)"
    R"("cachedInputTokens":800},"providerMetadata":{"anthropic":{"cacheCreationInputTokens":200}},)"
    R"("toolModelUsages":[{"toolName":"web_fetch","model":"openai:gpt-5-mini","timestamp":1796200001000,)"
    R"("usage":{"inputTokens":400,"outputTokens":50,"totalTokens":450}}]}})"
    "\n";

}  // namespace

TEST(mux_reads_replies_and_tool_model_calls) {
    const auto parsed = burndot::parse_mux_jsonl(kChat, "ws1", "/home/alice/.xum/sessions/ws1/chat.jsonl", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 2u);
    const auto& reply = parsed.records[0];
    CHECK(reply.source == burndot::Source::Mux);
    CHECK_EQ(reply.session_id, "ws1");
    CHECK_EQ(reply.model, "claude-sonnet-4-5");
    CHECK_EQ(reply.route_provider, "anthropic");
    CHECK_EQ(reply.timestamp_ms, 1796200000000);
    // Input includes both cache counts.
    CHECK_EQ(reply.input_tokens, 500);
    CHECK_EQ(reply.cache_read_tokens, 800);
    CHECK_EQ(reply.cache_creation_tokens, 200);
    // Output includes the reasoning.
    CHECK_EQ(reply.output_tokens, 300);
    CHECK_EQ(reply.reasoning_tokens, 100);
    CHECK_EQ(reply.dedup_key, "mux:a1");

    const auto& tool = parsed.records[1];
    CHECK_EQ(tool.model, "gpt-5-mini");
    CHECK_EQ(tool.route_provider, "openai");
    CHECK_EQ(tool.timestamp_ms, 1796200001000);
    CHECK_EQ(tool.input_tokens, 400);
    CHECK_EQ(tool.output_tokens, 50);
    CHECK_EQ(tool.dedup_key, "mux:a1#tool0");
}

TEST(mux_reads_headless_calls_older_rows_and_skips_bad_lines) {
    // A headless call (a title, a status line) has no message around it and no id.
    const auto headless = burndot::parse_mux_jsonl(
        R"({"timestamp":1796200002000,"source":"status","model":"google:gemini-2.5-flash",)"
        R"("usage":{"inputTokens":120,"outputTokens":30,"inputTokenDetails":{"cacheReadTokens":20}}})"
        "\n",
        "ws1", "p", 7);
    CHECK_EQ(headless.records.size(), 1u);
    CHECK_EQ(headless.records[0].model, "gemini-2.5-flash");
    CHECK_EQ(headless.records[0].input_tokens, 100);
    CHECK_EQ(headless.records[0].cache_read_tokens, 20);
    CHECK(headless.records[0].dedup_key.empty());
    CHECK(!headless.records[0].fingerprint.empty());

    // An Anthropic row written before Mux moved to the AI SDK 6 (2026-02-05) kept the cache outside input, even
    // when its input is the larger count. The same counts from another provider, or from Anthropic since, include
    // the cache.
    const auto sdk5 = burndot::parse_mux_jsonl(
        R"({"id":"b1","role":"assistant","metadata":{"timestamp":1767225600000,"model":"anthropic:claude-sonnet-4-5",)"
        R"("usage":{"inputTokens":5000,"outputTokens":40,"cachedInputTokens":800}}})"
        "\n"
        R"({"id":"b2","role":"assistant","metadata":{"timestamp":1767225600000,"model":"openai:gpt-5",)"
        R"("usage":{"inputTokens":5000,"outputTokens":40,"cachedInputTokens":800}}})"
        "\n"
        R"({"id":"b3","role":"assistant","metadata":{"timestamp":1772323200000,"model":"anthropic:claude-sonnet-4-5",)"
        R"("usage":{"inputTokens":5000,"outputTokens":40,"cachedInputTokens":800}}})"
        "\n",
        "ws2", "p", 7);
    CHECK_EQ(sdk5.records.size(), 3u);
    CHECK_EQ(sdk5.records[0].input_tokens, 5000);
    CHECK_EQ(sdk5.records[0].cache_read_tokens, 800);
    CHECK_EQ(sdk5.records[1].input_tokens, 4200);
    CHECK_EQ(sdk5.records[2].input_tokens, 4200);

    // A row whose input is below its cache can only have left the cache outside input: input is not taken below
    // zero. No time: the file's. No model: "unknown" (flagged, not guessed). Only a total: counted, not priced.
    const auto old = burndot::parse_mux_jsonl(
        R"({"id":"a2","role":"assistant","metadata":{"usage":{"inputTokens":10,"outputTokens":5,)"
        R"("cachedInputTokens":900}}})"
        "\n"
        R"({"id":"a3","role":"assistant","metadata":{"model":"xai:grok-4","usage":{"totalTokens":77}}})"
        "\n",
        "ws2", "p", 7);
    CHECK_EQ(old.records.size(), 2u);
    CHECK_EQ(old.records[0].input_tokens, 10);
    CHECK_EQ(old.records[0].cache_read_tokens, 900);
    CHECK_EQ(old.records[0].model, "unknown");
    CHECK_EQ(old.records[0].timestamp_ms, 7);
    CHECK_EQ(old.records[1].unexplained_tokens, 77);
    CHECK_EQ(old.records[1].input_tokens, 0);

    // A user row, a reply without usage, a zero usage: nothing. A fractional count: skipped with a warning. A
    // torn last line: skipped.
    const auto bad = burndot::parse_mux_jsonl(
        R"({"id":"u2","role":"user","metadata":{"usage":{"inputTokens":5}}})"
        "\n"
        R"({"id":"a4","role":"assistant","metadata":{"model":"openai:gpt-5"}})"
        "\n"
        R"({"id":"a5","role":"assistant","metadata":{"usage":{"inputTokens":0,"outputTokens":0}}})"
        "\n"
        R"({"id":"a6","role":"assistant","metadata":{"usage":{"inputTokens":1.5}}})"
        "\n"
        R"({"id":"a7","role":"assistant","metadata":{"usage":{"input)",
        "ws3", "p", 7);
    CHECK(bad.records.empty());
    CHECK_EQ(bad.warnings.size(), 2u);
}

TEST(mux_discovery_lists_only_chat_files_and_counts_a_copied_call_once) {
    const auto home = scratch("mux-home");
    const auto sessions = home / ".xum" / "sessions";
    write_file(sessions / "ws1" / "chat.jsonl", kChat);
    // Mux rotated the reply into the archive and has not yet rewritten chat.jsonl: still once.
    write_file(sessions / "ws1" / "chat-archive.jsonl", kChat);
    // A fork copied the history; a finished sub-agent's transcript was archived under its parent.
    write_file(sessions / "ws2" / "chat.jsonl", kChat);
    write_file(
        sessions / "ws1" / "subagent-transcripts" / "task1" / "chat.jsonl",
        R"({"id":"s1","role":"assistant","metadata":{"timestamp":1796200003000,"model":"anthropic:claude-haiku-4-5",)"
        R"("usage":{"inputTokens":60,"outputTokens":6}}})"
        "\n");
    write_file(
        sessions / "ws1" / "headless-usage.jsonl",
        R"({"timestamp":1796200004000,"model":"anthropic:claude-haiku-4-5","usage":{"inputTokens":9,"outputTokens":1}})"
        "\n");
    // Never listed: the session's other files, the home's config, secrets and an older home's other folders.
    write_file(sessions / "ws1" / "partial.json", "{}");
    write_file(sessions / "ws1" / "timeline.jsonl", kChat);
    write_file(sessions / "ws1" / "session-usage.json", "{}");
    write_file(home / ".xum" / "config.json", "{}");
    write_file(home / ".xum" / "secrets.json", "{}");
    write_file(home / ".xum" / "chat.jsonl", kChat);
    write_file(home / ".mux" / "sessions" / "ws9" / "chat.jsonl", kChat);

    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Mux);
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 6u);
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        CHECK(file.source == burndot::Source::Mux);
        auto parsed = burndot::parse_log_file(file);
        CHECK(parsed.warnings.empty());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    CHECK_EQ(rows.size(), 10u);
    rows = burndot::dedup_mux(std::move(rows));
    // The reply and its tool call once each, the sub-agent's reply and the headless call.
    CHECK_EQ(rows.size(), 4u);
    bool subagent = false;
    for (const auto& row : rows) {
        if (row.model == "claude-haiku-4-5" && row.input_tokens == 60) {
            subagent = true;
            CHECK_EQ(row.session_id, "task1");
        }
    }
    CHECK(subagent);

    // XUM_ROOT wins over MUX_ROOT and replaces the default homes; a root may be the sessions folder itself.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Mux, 1) = burndot::path_to_utf8(home / ".mux");
    CHECK_EQ(burndot::discover_logs(custom).files.size(), 1u);
    custom.env_of(burndot::Source::Mux, 0) = burndot::path_to_utf8(sessions);
    CHECK_EQ(burndot::discover_logs(custom).files.size(), 5u);
    custom.env_of(burndot::Source::Mux, 0) = burndot::path_to_utf8(home / "missing");
    const auto none = burndot::discover_logs(custom);
    CHECK(none.files.empty());
    CHECK_EQ(none.searched.size(), 1u);
    std::filesystem::remove_all(home);
}
