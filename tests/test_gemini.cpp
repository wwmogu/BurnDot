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

std::string reply(const char* id, const char* time, const char* model, const char* tokens) {
    return std::string("{\"id\":\"") + id + "\",\"timestamp\":\"" + time + "\",\"type\":\"gemini\",\"content\":[]," +
           "\"model\":\"" + model + "\",\"tokens\":" + tokens + "}\n";
}

// The JSONL a current Gemini CLI writes: metadata, a user message, a reply saved before and after its
// token counts arrived, a rewind, a patch and a metadata update.
std::string jsonl_chat() {
    return std::string("{\"sessionId\":\"sess-a\",\"projectHash\":\"acme\",\"startTime\":\"2026-11-20T01:00:00Z\",") +
           "\"lastUpdated\":\"2026-11-20T01:00:00Z\",\"kind\":\"main\"}\n" +
           "{\"id\":\"u1\",\"timestamp\":\"2026-11-20T01:00:01Z\",\"type\":\"user\",\"content\":[{\"text\":\"hi\"}]}"
           "\n" +
           "{\"id\":\"m1\",\"timestamp\":\"2026-11-20T01:00:03Z\",\"type\":\"gemini\",\"content\":[]," +
           "\"model\":\"gemini-2.5-pro\"}\n" +
           reply("m1", "2026-11-20T01:00:03Z", "gemini-2.5-pro",
                 "{\"input\":1200,\"output\":80,\"cached\":1000,\"thoughts\":40,\"tool\":5,\"total\":1325}") +
           "{\"$set\":{\"lastUpdated\":\"2026-11-20T01:00:04Z\"}}\n" +
           reply("m2", "2026-11-20T01:01:00Z", "gemini-2.5-flash",
                 "{\"input\":300,\"output\":20,\"cached\":0,\"thoughts\":0,\"tool\":0,\"total\":320}") +
           "{\"$rewindTo\":\"m2\"}\n" + "{\"$patch\":{\"id\":\"m1\",\"content\":[]}}\n";
}

}  // namespace

TEST(gemini_jsonl_counts_each_reply_once_with_cache_and_thoughts_split) {
    const auto parsed = burndot::parse_gemini_chat(jsonl_chat(), "acme", "/home/alice/chat.jsonl", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 2u);
    const auto& first = parsed.records[0];
    CHECK(first.source == burndot::Source::Gemini);
    CHECK_EQ(first.session_id, "sess-a");
    CHECK_EQ(first.project, "acme");
    CHECK_EQ(first.model, "gemini-2.5-pro");
    // input 1200 includes the 1000 cached; the 5 tool-prompt tokens are input too.
    CHECK_EQ(first.input_tokens, 205);
    CHECK_EQ(first.cache_read_tokens, 1000);
    // Thinking is billed as output.
    CHECK_EQ(first.output_tokens, 120);
    CHECK_EQ(first.reasoning_tokens, 40);
    CHECK_EQ(first.timestamp_ms, stamp("2026-11-20T01:00:03Z"));
    CHECK_EQ(first.dedup_key, "sess-a:m1");
    // The rewound reply was still spent.
    CHECK_EQ(parsed.records[1].model, "gemini-2.5-flash");
    CHECK_EQ(parsed.records[1].input_tokens, 300);
}

TEST(gemini_reads_an_older_json_document_and_a_cache_counted_on_top) {
    const std::string document =
        "{\"sessionId\":\"sess-b\",\"projectHash\":\"acme\",\"startTime\":\"2026-11-21T00:00:00Z\","
        "\"messages\":[{\"id\":\"u1\",\"timestamp\":\"2026-11-21T00:00:01Z\",\"type\":\"user\",\"content\":\"x\"},"
        // total = input + output + cached: the cache was counted on top of input, not inside it.
        "{\"id\":\"m1\",\"timestamp\":\"2026-11-21T00:00:02Z\",\"type\":\"gemini\",\"content\":\"y\","
        "\"model\":\"gemini-2.5-flash\",\"tokens\":{\"input\":100,\"output\":10,\"cached\":50,\"total\":160}},"
        // No timestamp: the file time is used. No model: "unknown", so it is flagged rather than free.
        "{\"id\":\"m2\",\"type\":\"gemini\",\"content\":\"z\",\"tokens\":{\"input\":7,\"output\":3}},"
        "{\"id\":\"m3\",\"type\":\"gemini\",\"content\":\"z\",\"tokens\":{\"input\":0,\"output\":0}}]}";
    const auto parsed = burndot::parse_gemini_chat(document, "acme", "chat.json", 4321);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 2u);
    CHECK_EQ(parsed.records[0].input_tokens, 100);
    CHECK_EQ(parsed.records[0].cache_read_tokens, 50);
    CHECK_EQ(parsed.records[0].session_id, "sess-b");
    CHECK_EQ(parsed.records[1].timestamp_ms, 4321);
    CHECK_EQ(parsed.records[1].model, "unknown");
}

TEST(gemini_rejects_bad_counts_and_reports_a_torn_last_line) {
    const std::string text = "{\"sessionId\":\"sess-c\"}\n" +
                             reply("m1", "2026-11-22T00:00:00Z", "gemini-2.5-pro", "{\"input\":1.5,\"output\":2}") +
                             reply("m2", "2026-11-22T00:00:01Z", "gemini-2.5-pro", "{\"input\":-4,\"output\":2}") +
                             "{\"id\":\"m3\",\"type\":\"gem";
    const auto parsed = burndot::parse_gemini_chat(text, "", "chat.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].input_tokens, 0);  // a negative count reads as 0
    CHECK_EQ(parsed.records[0].output_tokens, 2);
    CHECK_EQ(parsed.warnings.size(), 2u);
    CHECK(parsed.warnings[0].kind == burndot::WarningKind::Skipped);  // the fractional count
    CHECK(parsed.warnings[1].kind == burndot::WarningKind::Skipped);  // the torn last line
}

TEST(gemini_discovery_reads_only_chats_and_dedups_a_resumed_copy) {
    const auto home = scratch("gemini");
    const auto tmp = home / ".gemini" / "tmp";
    write_file(tmp / "acme" / "chats" / "session-2026-11-20T01-00-sess.jsonl", jsonl_chat());
    // The older .json copy of the same chat: m1 only, saved the same way. Counted once.
    write_file(tmp / "acme" / "chats" / "session-2026-11-20T01-00-sess.json",
               "{\"sessionId\":\"sess-a\",\"messages\":[" +
                   reply("m1", "2026-11-20T01:00:03Z", "gemini-2.5-pro",
                         "{\"input\":1200,\"output\":80,\"cached\":1000,\"thoughts\":40,\"tool\":5,\"total\":1325}") +
                   "]}");
    // A sub-agent chat one folder deeper.
    write_file(tmp / "acme" / "chats" / "sess-a" / "sub.jsonl",
               "{\"sessionId\":\"sub-1\",\"kind\":\"subagent\"}\n" +
                   reply("s1", "2026-11-20T02:00:00Z", "gemini-2.5-flash", "{\"input\":10,\"output\":1}"));
    // Files that must never be listed: typed prompts, settings, credentials, Antigravity's store.
    write_file(tmp / "acme" / "logs.json", "[{\"message\":\"secret prompt\"}]");
    write_file(tmp / "acme" / "checkpoint.json", "{}");
    write_file(home / ".gemini" / "settings.json", "{}");
    write_file(home / ".gemini" / "oauth_creds.json", "{\"access_token\":\"synthetic\"}");
    write_file(
        home / ".gemini" / "antigravity" / "brain" / "c" / ".system_generated" / "logs" / "transcript_full.jsonl",
        "{}\n");

    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Gemini);
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 3u);
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        CHECK(file.source == burndot::Source::Gemini);
        CHECK_EQ(file.project, "acme");
        auto parsed = burndot::parse_log_file(file);
        CHECK(parsed.warnings.empty());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    CHECK_EQ(rows.size(), 4u);
    rows = burndot::dedup_gemini(std::move(rows));
    CHECK_EQ(rows.size(), 3u);

    // GEMINI_DATA_DIR replaces the default; it may name the tmp folder or one project folder.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Gemini, 0) = burndot::path_to_utf8(tmp / "acme");
    CHECK_EQ(burndot::discover_logs(custom).files.size(), 3u);
    custom.env_of(burndot::Source::Gemini, 0) = burndot::path_to_utf8(home / "missing");
    const auto none = burndot::discover_logs(custom);
    CHECK(none.files.empty());
    CHECK_EQ(none.searched.size(), 1u);
    std::filesystem::remove_all(home);
}
