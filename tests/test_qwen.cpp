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

// One assistant record. extra goes inside the object, after usageMetadata.
std::string reply(const char* uuid, const std::string& usage, const std::string& extra = "") {
    return std::string("{\"uuid\":\"") + uuid +
           "\",\"parentUuid\":null,\"sessionId\":\"sess-a\",\"timestamp\":\"2026-11-20T01:00:03Z\","
           "\"type\":\"assistant\",\"cwd\":\"/home/alice/acme\",\"model\":\"qwen3-coder-plus\","
           "\"message\":{\"role\":\"model\",\"parts\":[{\"text\":\"ok\"}]},\"usageMetadata\":" +
           usage + extra + "}\n";
}

constexpr const char* kSessionFile = "0a1b2c3d-4e5f-4a6b-8c7d-0e1f2a3b4c5d.jsonl";

}  // namespace

TEST(qwen_splits_cache_and_counts_thinking_once) {
    const std::string text =
        std::string("{\"uuid\":\"u0\",\"sessionId\":\"sess-a\",\"timestamp\":\"2026-11-20T01:00:01Z\",") +
        "\"type\":\"user\",\"message\":{\"role\":\"user\",\"parts\":[{\"text\":\"hi\"}]}}\n" +
        // An OpenAI-style API: the candidates are the whole completion, thinking included.
        reply("u1", R"({"promptTokenCount":1000,"candidatesTokenCount":200,"cachedContentTokenCount":400,)"
                    R"("thoughtsTokenCount":50,"totalTokenCount":1200})") +
        // The Gemini API: thinking comes on top of the candidates, and the total says so.
        reply("u2", R"({"promptTokenCount":1000,"candidatesTokenCount":200,"cachedContentTokenCount":400,)"
                    R"("thoughtsTokenCount":50,"totalTokenCount":1250})") +
        // No candidates count: the rest of the total is the reply.
        reply("u3", R"({"promptTokenCount":100,"totalTokenCount":160,"thoughtsTokenCount":10})") +
        // Only a total: counted, not priced.
        reply("u4", R"({"totalTokenCount":321})") +
        // Nothing spent.
        reply("u5", R"({"promptTokenCount":0,"candidatesTokenCount":0,"totalTokenCount":0})") +
        "{\"uuid\":\"s1\",\"type\":\"system\",\"subtype\":\"ui_telemetry\",\"systemPayload\":{}}\n";
    const auto parsed = burndot::parse_qwen_chat(text, "acme", "fallback", "/home/alice/chat.jsonl", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 4u);

    const auto& openai = parsed.records[0];
    CHECK(openai.source == burndot::Source::Qwen);
    CHECK_EQ(openai.project, "acme");
    CHECK_EQ(openai.session_id, "sess-a");
    CHECK_EQ(openai.model, "qwen3-coder-plus");
    CHECK_EQ(openai.dedup_key, "qwen:u1");
    CHECK_EQ(openai.timestamp_ms, stamp("2026-11-20T01:00:03Z"));
    CHECK_EQ(openai.input_tokens, 600);
    CHECK_EQ(openai.cache_read_tokens, 400);
    CHECK_EQ(openai.output_tokens, 200);
    CHECK_EQ(openai.reasoning_tokens, 50);

    const auto& gemini = parsed.records[1];
    CHECK_EQ(gemini.input_tokens, 600);
    CHECK_EQ(gemini.cache_read_tokens, 400);
    CHECK_EQ(gemini.output_tokens, 250);
    CHECK_EQ(gemini.reasoning_tokens, 50);

    const auto& no_candidates = parsed.records[2];
    CHECK_EQ(no_candidates.input_tokens, 100);
    CHECK_EQ(no_candidates.output_tokens, 60);
    CHECK_EQ(no_candidates.reasoning_tokens, 10);

    const auto& total_only = parsed.records[3];
    CHECK_EQ(total_only.input_tokens, 0);
    CHECK_EQ(total_only.output_tokens, 0);
    CHECK_EQ(total_only.unexplained_tokens, 321);
}

TEST(qwen_counts_a_tool_prompt_in_the_total_as_input) {
    // Gemini API: total = prompt + candidates + thoughts + a tool-use prompt.
    const auto parsed = burndot::parse_qwen_chat(
        reply("u1", R"({"promptTokenCount":500,"candidatesTokenCount":40,"thoughtsTokenCount":10,)"
                    R"("toolUsePromptTokenCount":5,"totalTokenCount":555})"),
        "acme", "fallback", "/home/alice/chat.jsonl", 7);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].input_tokens, 505);
    CHECK_EQ(parsed.records[0].output_tokens, 50);
    CHECK_EQ(parsed.records[0].reasoning_tokens, 10);
}

TEST(qwen_branch_copy_and_missing_ids_fall_back) {
    const std::string text =
        // A /branch copy: the new session's record names the original.
        reply("u1", R"({"promptTokenCount":100,"candidatesTokenCount":10,"totalTokenCount":110})",
              R"(,"forkedFrom":{"sessionId":"sess-parent","messageUuid":"u1"})") +
        // No uuid, session or model.
        R"({"type":"assistant","timestamp":"bad","usageMetadata":{"promptTokenCount":7,"candidatesTokenCount":1}})"
        "\n";
    const auto parsed = burndot::parse_qwen_chat(text, "acme", "fallback", "/home/alice/chat.jsonl", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 2u);
    CHECK_EQ(parsed.records[0].session_id, "sess-parent");
    CHECK_EQ(parsed.records[0].dedup_key, "qwen:u1");
    CHECK_EQ(parsed.records[1].session_id, "fallback");
    CHECK_EQ(parsed.records[1].model, "unknown");
    CHECK(parsed.records[1].dedup_key.empty());
    CHECK_EQ(parsed.records[1].timestamp_ms, 7);
}

TEST(qwen_rejects_bad_counts_and_reports_a_torn_last_line) {
    const std::string text = reply("u1", R"({"promptTokenCount":1.5,"candidatesTokenCount":1})") +
                             reply("u2", R"({"promptTokenCount":10,"candidatesTokenCount":1})") +
                             R"({"type":"assistant","usageMetadata":{"promptTokenCount":3)";
    const auto parsed = burndot::parse_qwen_chat(text, "acme", "fallback", "/home/alice/chat.jsonl", 7);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.warnings.size(), 2u);
    CHECK(parsed.warnings[0].message == "Line 1: unsupported token count");
    CHECK(parsed.warnings[0].kind == burndot::WarningKind::Skipped);
    CHECK(parsed.warnings[1].message == "Line 3: Torn last line was skipped");
}

TEST(qwen_discovery_reads_only_chats_and_counts_a_branch_copy_once) {
    const auto home = scratch("qwen-home");
    const auto projects = home / ".qwen" / "projects";
    const auto chats = projects / "-home-alice-acme" / "chats";
    const std::string usage = R"({"promptTokenCount":100,"candidatesTokenCount":10,"totalTokenCount":110})";
    write_file(chats / kSessionFile, reply("u1", usage) + reply("u2", usage));
    // A branch of it: the same records under a new session.
    write_file(chats / "1a1b2c3d-4e5f-4a6b-8c7d-0e1f2a3b4c5d.jsonl",
               reply("u1", usage, R"(,"forkedFrom":{"sessionId":"sess-a","messageUuid":"u1"})"));
    write_file(chats / "archive" / "2a1b2c3d-4e5f-4a6b-8c7d-0e1f2a3b4c5d.jsonl", reply("u3", usage));
    // Not chats: a session's prompt ledger, runtime file, deeper folders, other project files, settings and
    // sign-in.
    write_file(chats / "0a1b2c3d-4e5f-4a6b-8c7d-0e1f2a3b4c5d.ledger.jsonl", reply("x1", usage));
    write_file(chats / "0a1b2c3d-4e5f-4a6b-8c7d-0e1f2a3b4c5d.runtime.json", "{}");
    write_file(chats / "archive" / "old" / kSessionFile, reply("x2", usage));
    write_file(chats / "notes" / kSessionFile, reply("x3", usage));
    write_file(projects / "-home-alice-acme" / kSessionFile, reply("x4", usage));
    write_file(home / ".qwen" / "settings.json", "{}");
    write_file(home / ".qwen" / "oauth_creds.json", "{\"access_token\":\"synthetic\"}");

    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Qwen);
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 3u);
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        CHECK(file.source == burndot::Source::Qwen);
        CHECK_EQ(file.project, "-home-alice-acme");
        auto parsed = burndot::parse_log_file(file);
        CHECK(parsed.warnings.empty());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    CHECK_EQ(rows.size(), 4u);
    rows = burndot::dedup_qwen(std::move(rows));
    CHECK_EQ(rows.size(), 3u);

    // QWEN_RUNTIME_DIR wins over QWEN_HOME; either may name the home, the projects folder or one project.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Qwen, 1) = burndot::path_to_utf8(home / "missing");
    CHECK(burndot::discover_logs(custom).files.empty());
    custom.env_of(burndot::Source::Qwen, 0) = burndot::path_to_utf8(projects / "-home-alice-acme");
    CHECK_EQ(burndot::discover_logs(custom).files.size(), 3u);
    custom.env_of(burndot::Source::Qwen, 0) = burndot::path_to_utf8(projects);
    CHECK_EQ(burndot::discover_logs(custom).files.size(), 3u);
    custom.env_of(burndot::Source::Qwen, 0) = burndot::path_to_utf8(home / "missing");
    const auto none = burndot::discover_logs(custom);
    CHECK(none.files.empty());
    CHECK_EQ(none.searched.size(), 1u);
    std::filesystem::remove_all(home);
}
