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

std::int64_t stamp(const char* text) {
    std::int64_t ms = 0;
    CHECK(burndot::parse_timestamp_ms(text, ms));
    return ms;
}

constexpr const char* kSession = "manicode/acme/2026-11-20T01-00-00.000Z";

constexpr const char* kChat =
    R"([{"id":"u1","variant":"user","content":"synthetic","timestamp":"2026-11-20T01:00:10.000Z"},)"
    // Anthropic-style counts on metadata.usage.
    R"({"id":"a1","variant":"ai","credits":12,"timestamp":"2026-11-20T01:00:30.000Z",)"
    R"("metadata":{"model":"claude-sonnet-4-5","usage":{"inputTokens":100,"outputTokens":50,)"
    R"("cacheCreationInputTokens":20,"cacheReadInputTokens":3000,"credits":1.25}}},)"
    // OpenAI-style counts on metadata.codebuff.usage: the cached part is inside the prompt count.
    R"({"id":"a2","variant":"agent","createdAt":1795654800,)"
    R"("metadata":{"codebuff":{"usage":{"model":"gpt-5","promptTokens":1000,"completionTokens":40,)"
    R"("promptTokensDetails":{"cachedTokens":800},"totalTokens":1100}}}},)"
    // Only a stashed run state; the newest assistant entry with usage counts. No time of its own.
    R"({"id":"a3","variant":"ai","metadata":{"runState":{"sessionState":{"mainAgentState":{"messageHistory":[)"
    R"({"role":"assistant","providerOptions":{"usage":{"inputTokens":9,"outputTokens":9}}},)"
    R"({"role":"user","content":"synthetic"},)"
    R"({"role":"assistant","providerOptions":{"codebuff":{"model":"gemini-2.5-pro",)"
    R"("usage":{"input_tokens":70,"output_tokens":7}}}}]}}}}},)"
    // Credits only, or nothing: not counted.
    R"({"id":"a4","variant":"ai","credits":3,"metadata":{}},)"
    R"({"id":"a5","variant":"ai"}])";

}  // namespace

TEST(codebuff_reads_usage_from_each_place_a_message_keeps_it) {
    const auto parsed = burndot::parse_codebuff_chat(kChat, kSession, "acme", "/home/alice/chat-messages.json", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 3u);

    const auto& direct = parsed.records[0];
    CHECK(direct.source == burndot::Source::Codebuff);
    CHECK_EQ(direct.session_id, kSession);
    CHECK_EQ(direct.project, "acme");
    CHECK_EQ(direct.model, "claude-sonnet-4-5");
    CHECK_EQ(direct.timestamp_ms, stamp("2026-11-20T01:00:30Z"));
    CHECK_EQ(direct.input_tokens, 100);
    CHECK_EQ(direct.output_tokens, 50);
    CHECK_EQ(direct.cache_creation_tokens, 20);
    CHECK_EQ(direct.cache_read_tokens, 3000);
    CHECK_EQ(direct.dedup_key, std::string("codebuff:") + kSession + ":a1");

    const auto& openai = parsed.records[1];
    CHECK_EQ(openai.model, "gpt-5");
    CHECK_EQ(openai.timestamp_ms, 1795654800000);
    CHECK_EQ(openai.input_tokens, 200);
    CHECK_EQ(openai.cache_read_tokens, 800);
    CHECK_EQ(openai.output_tokens, 40);
    CHECK_EQ(openai.unexplained_tokens, 60);

    const auto& stashed = parsed.records[2];
    CHECK_EQ(stashed.model, "gemini-2.5-pro");
    CHECK_EQ(stashed.input_tokens, 70);
    CHECK_EQ(stashed.output_tokens, 7);
    // The chat folder's name is the chat's start.
    CHECK_EQ(stashed.timestamp_ms, stamp("2026-11-20T01:00:00Z"));
}

TEST(codebuff_places_the_ai_sdk_cached_count_by_the_total_or_the_model) {
    const auto parsed = burndot::parse_codebuff_chat(
        // OpenAI through the AI SDK: the total says the cached part is inside the input.
        R"([{"id":"a1","variant":"ai","metadata":{"model":"gpt-5","usage":{"inputTokens":1000,"outputTokens":50,)"
        R"("reasoningTokens":20,"cachedInputTokens":600,"totalTokens":1050}}},)"
        // Anthropic through the AI SDK: the total says it is beside the input.
        R"({"id":"a2","variant":"ai","metadata":{"model":"claude-sonnet-4-5","usage":{"inputTokens":10,)"
        R"("outputTokens":5,"cachedInputTokens":600,"totalTokens":615}}},)"
        // No total: a Claude model keeps it beside, any other model inside.
        R"({"id":"a3","variant":"ai","metadata":{"model":"claude-haiku-4-5","usage":{"inputTokens":10,)"
        R"("outputTokens":5,"cachedInputTokens":600}}},)"
        R"({"id":"a4","variant":"ai","metadata":{"model":"gpt-5","usage":{"inputTokens":700,)"
        R"("outputTokens":5,"cachedInputTokens":600}}}])",
        kSession, "acme", "/home/alice/chat-messages.json", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 4u);
    CHECK_EQ(parsed.records[0].input_tokens, 400);
    CHECK_EQ(parsed.records[0].cache_read_tokens, 600);
    CHECK_EQ(parsed.records[0].output_tokens, 50);
    CHECK_EQ(parsed.records[0].reasoning_tokens, 20);
    CHECK_EQ(parsed.records[0].unexplained_tokens, 0);
    CHECK_EQ(parsed.records[1].input_tokens, 10);
    CHECK_EQ(parsed.records[1].cache_read_tokens, 600);
    CHECK_EQ(parsed.records[2].input_tokens, 10);
    CHECK_EQ(parsed.records[2].cache_read_tokens, 600);
    CHECK_EQ(parsed.records[3].input_tokens, 100);
    CHECK_EQ(parsed.records[3].cache_read_tokens, 600);
}

TEST(codebuff_flags_bad_counts_and_skips_a_torn_chat) {
    const auto bad = burndot::parse_codebuff_chat(
        R"([{"variant":"ai","metadata":{"usage":{"inputTokens":1.5}}},{"variant":"ai","metadata":{"usage":{"inputTokens":4}}}])",
        "manicode/acme/not-a-time", "acme", "/home/alice/chat-messages.json", 7);
    CHECK_EQ(bad.records.size(), 1u);
    CHECK_EQ(bad.warnings.size(), 1u);
    CHECK(bad.warnings[0].message == "Message 1: unsupported token count");
    // No model and no time anywhere: "unknown", dated by the file.
    CHECK_EQ(bad.records[0].model, "unknown");
    CHECK_EQ(bad.records[0].timestamp_ms, 7);
    // Without an id, its place in the chat names the message, so two roots still count it once.
    CHECK_EQ(bad.records[0].dedup_key, "codebuff:manicode/acme/not-a-time:#1");

    const auto torn = burndot::parse_codebuff_chat(R"([{"variant":"ai")", kSession, "acme", "p", 7);
    CHECK(torn.records.empty());
    CHECK(torn.unread);
    CHECK(burndot::parse_codebuff_chat(R"({"messages":[]})", kSession, "acme", "p", 7).unread);
}

TEST(codebuff_discovery_reads_every_channel_and_only_chat_files) {
    const auto home = scratch("codebuff-home");
    const auto config = home / ".config";
    const auto chat = config / "manicode" / "projects" / "acme" / "chats" / "2026-11-20T01-00-00.000Z";
    write_file(chat / "chat-messages.json", kChat);
    write_file(chat / "run-state.json", "{}");
    write_file(
        config / "manicode-dev" / "projects" / "acme" / "chats" / "2026-11-21T01-00-00.000Z" / "chat-messages.json",
        R"([{"id":"a1","variant":"ai","metadata":{"usage":{"inputTokens":5}}}])");
    // Not chats: Codebuff's own files and a stray copy outside chats/.
    write_file(config / "manicode" / "credentials.json", "{}");
    write_file(config / "manicode" / "projects" / "acme" / "chat-messages.json", kChat);

    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) {
        options.set_loaded(spec.id, spec.id == burndot::Source::Codebuff);
    }
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 2u);
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        CHECK(file.source == burndot::Source::Codebuff);
        CHECK_EQ(file.project, "acme");
        auto parsed = burndot::parse_log_file(file);
        CHECK(parsed.warnings.empty());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    // The same chat id in two channels is two chats.
    CHECK_EQ(rows.size(), 4u);
    bool dev = false;
    for (const auto& row : rows) dev = dev || row.session_id == "manicode-dev/acme/2026-11-21T01-00-00.000Z";
    CHECK(dev);

    // CODEBUFF_DATA_DIR replaces the channels; a root may be a channel or its projects folder. The same chat
    // through two roots counts once.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Codebuff, 0) =
        burndot::path_to_utf8(config / "manicode") + "," + burndot::path_to_utf8(config / "manicode" / "projects");
    const auto both = burndot::discover_logs(custom);
    CHECK_EQ(both.files.size(), 2u);
    rows.clear();
    for (const auto& file : both.files) {
        auto parsed = burndot::parse_log_file(file);
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    CHECK_EQ(burndot::dedup_codebuff(std::move(rows)).size(), 3u);
    std::filesystem::remove_all(home);
}
