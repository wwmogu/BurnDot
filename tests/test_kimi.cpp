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

// A Kimi CLI step. usage is the token_usage object.
std::string step(const char* id, const std::string& usage, const char* seconds = "1796212800.5") {
    std::string payload = "{\"token_usage\":" + usage;
    if (id) payload += std::string(",\"message_id\":\"") + id + "\"";
    return std::string("{\"timestamp\":") + seconds + ",\"message\":{\"type\":\"StatusUpdate\",\"payload\":" + payload +
           ",\"context_usage\":0.1}}}\n";
}

// A Kimi Code usage record.
std::string record(const char* scope, const std::string& usage, const char* model = "kimi-code/kimi-for-coding") {
    return std::string("{\"type\":\"usage.record\",\"model\":\"") + model + "\",\"usage\":" + usage +
           ",\"usageScope\":\"" + scope + "\",\"time\":1796212800000}\n";
}

}  // namespace

TEST(kimi_cli_steps_split_cache_and_name_no_model) {
    const std::string text =
        std::string("{\"type\":\"metadata\",\"protocol_version\":\"1.3\"}\n") +
        "{\"timestamp\":1796212800.1,\"message\":{\"type\":\"TurnBegin\",\"payload\":{\"user_input\":\"hello\"}}}\n" +
        step("m1", R"({"input_other":100,"output":50,"input_cache_read":10,"input_cache_creation":20})") +
        // The total holds 40 tokens the parts do not explain.
        step("m2", R"({"input_other":100,"output":5,"total":145})") +
        // Nothing spent.
        step("m3", R"({"input_other":0,"output":0})");
    const auto parsed = burndot::parse_kimi_wire(text, "acme", "sess-a", "/home/alice/wire.jsonl", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 2u);
    const auto& first = parsed.records[0];
    CHECK(first.source == burndot::Source::Kimi);
    CHECK_EQ(first.project, "acme");
    CHECK_EQ(first.session_id, "sess-a");
    CHECK_EQ(first.model, "unknown");
    CHECK_EQ(first.timestamp_ms, 1796212800500);
    CHECK_EQ(first.input_tokens, 100);
    CHECK_EQ(first.output_tokens, 50);
    CHECK_EQ(first.cache_read_tokens, 10);
    CHECK_EQ(first.cache_creation_tokens, 20);
    CHECK_EQ(first.dedup_key, "kimi:sess-a:m1");
    CHECK_EQ(parsed.records[1].input_tokens, 100);
    CHECK_EQ(parsed.records[1].output_tokens, 5);
    CHECK_EQ(parsed.records[1].unexplained_tokens, 40);
}

TEST(kimi_code_counts_every_request_whatever_its_scope) {
    const std::string text =
        record("turn", R"({"inputOther":3000,"output":70,"inputCacheRead":14000,"inputCacheCreation":0})") +
        record("turn", R"({"inputOther":2000,"output":130,"inputCacheRead":6000,"inputCacheCreation":100})",
               "kimi-k2.6") +
        // A compaction and a prompt prediction are requests of their own.
        record("session", R"({"inputOther":5000,"output":200,"inputCacheRead":0,"inputCacheCreation":0})") +
        record("prediction", R"({"inputOther":40,"output":8})");
    const auto parsed = burndot::parse_kimi_wire(text, "acme", "sess-b", "/home/alice/wire.jsonl", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 4u);
    CHECK_EQ(parsed.records[2].input_tokens, 5000);
    CHECK_EQ(parsed.records[3].output_tokens, 8);
    CHECK_EQ(parsed.records[0].model, "kimi-for-coding");
    CHECK_EQ(parsed.records[0].timestamp_ms, 1796212800000);
    CHECK_EQ(parsed.records[0].input_tokens, 3000);
    CHECK_EQ(parsed.records[0].cache_read_tokens, 14000);
    CHECK(parsed.records[0].dedup_key.empty());
    CHECK_EQ(parsed.records[1].model, "kimi-k2.6");
    CHECK_EQ(parsed.records[1].cache_creation_tokens, 100);
}

TEST(kimi_rejects_bad_counts_and_reports_a_torn_last_line) {
    const std::string text = step("m1", R"({"input_other":1.5,"output":1})") + step("m2", R"({"input_other":10})") +
                             R"({"timestamp":1,"message":{"type":"StatusUpdate","payload":{"token_usage":{"output":3)";
    const auto parsed = burndot::parse_kimi_wire(text, "acme", "sess-a", "/home/alice/wire.jsonl", 7);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.warnings.size(), 2u);
    CHECK(parsed.warnings[0].message == "Line 1: unsupported token count");
    CHECK(parsed.warnings[1].message == "Line 3: Torn last line was skipped");
}

TEST(kimi_dedup_keeps_the_copy_of_a_step_with_output) {
    const std::string text = step("m1", R"({"input_other":100,"total":150})") +
                             step("m1", R"({"input_other":100,"output":50,"total":150})") +
                             step("m1", R"({"input_other":100,"total":150})");
    auto rows = burndot::parse_kimi_wire(text, "acme", "sess-a", "/home/alice/wire.jsonl", 7).records;
    CHECK_EQ(rows.size(), 3u);
    rows = burndot::dedup_kimi(std::move(rows));
    CHECK_EQ(rows.size(), 1u);
    CHECK_EQ(rows[0].output_tokens, 50);
    CHECK_EQ(rows[0].input_tokens, 100);
    CHECK_EQ(rows[0].unexplained_tokens, 0);
}

TEST(kimi_discovery_reads_only_wire_files_of_both_homes) {
    const auto home = scratch("kimi-home");
    const std::string usage = R"({"input_other":100,"output":10})";
    write_file(home / ".kimi/sessions/acme/sess-a/wire.jsonl", step("m1", usage));
    write_file(home / ".kimi-code/sessions/acme/sess-b/wire.jsonl", record("turn", R"({"inputOther":10,"output":1})"));
    write_file(home / ".kimi-code/sessions/acme/sess-b/agents/agent-1/wire.jsonl",
               record("turn", R"({"inputOther":20,"output":2})"));
    // Not usage: the conversation, the config with keys, a stray wire file at the wrong depth.
    write_file(home / ".kimi/sessions/acme/sess-a/context.jsonl", step("x1", usage));
    write_file(home / ".kimi/config.json", "{\"providers\":{\"kimi\":{\"api_key\":\"synthetic\"}}}");
    write_file(home / ".kimi/sessions/acme/wire.jsonl", step("x2", usage));
    write_file(home / ".kimi/sessions/acme/sess-a/notes/deep/wire.jsonl", step("x3", usage));

    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Kimi);
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 3u);
    int agent_rows = 0;
    for (const auto& file : found.files) {
        CHECK(file.source == burndot::Source::Kimi);
        CHECK_EQ(file.project, "acme");
        const auto parsed = burndot::parse_log_file(file);
        CHECK(parsed.warnings.empty());
        CHECK_EQ(parsed.records.size(), 1u);
        if (parsed.records[0].input_tokens == 20) {
            ++agent_rows;
            CHECK_EQ(parsed.records[0].session_id, "sess-b");
        }
    }
    CHECK_EQ(agent_rows, 1);

    // KIMI_SHARE_DIR replaces both homes; it may name a home or its sessions folder.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Kimi, 0) = burndot::path_to_utf8(home / ".kimi" / "sessions");
    CHECK_EQ(burndot::discover_logs(custom).files.size(), 1u);
    custom.env_of(burndot::Source::Kimi, 0) = burndot::path_to_utf8(home / "missing");
    const auto none = burndot::discover_logs(custom);
    CHECK(none.files.empty());
    CHECK_EQ(none.searched.size(), 1u);
    std::filesystem::remove_all(home);
}
