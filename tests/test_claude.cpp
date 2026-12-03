#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include <filesystem>
#include <fstream>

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

const char* kStream =
    "{\"type\":\"assistant\",\"timestamp\":\"2026-03-11T02:40:21.204Z\",\"requestId\":\"req_x\",\"sessionId\":\"sess\","
    "\"message\":{\"id\":\"msg_x\",\"model\":\"claude-sonnet-4-20250514\",\"usage\":{\"input_tokens\":3,"
    "\"cache_creation_input_tokens\":2285,\"cache_read_input_tokens\":22137,\"output_tokens\":2}}}\n"
    "{\"type\":\"assistant\",\"timestamp\":\"2026-03-11T02:40:22.650Z\",\"requestId\":\"req_x\",\"sessionId\":\"sess\","
    "\"message\":{\"id\":\"msg_x\",\"model\":\"claude-sonnet-4-20250514\",\"usage\":{\"input_tokens\":3,"
    "\"cache_creation_input_tokens\":2285,\"cache_read_input_tokens\":22137,\"output_tokens\":1093}}}\n";

}  // namespace

TEST(claude_streaming_snapshot_keeps_the_larger_output) {
    auto parsed = burndot::parse_claude_jsonl(kStream, "proj", "sess.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 2u);
    auto deduped = burndot::dedup_claude(std::move(parsed.records));
    CHECK_EQ(deduped.size(), 1u);
    CHECK_EQ(deduped[0].output_tokens, 1093);
    CHECK_EQ(deduped[0].input_tokens, 3);
    CHECK_EQ(deduped[0].cache_read_tokens, 22137);
    CHECK_EQ(deduped[0].dedup_key, "msg_x:req_x");
}

TEST(claude_streaming_snapshot_is_order_independent) {
    const char* reversed =
        "{\"type\":\"assistant\",\"timestamp\":\"2026-03-11T02:40:22.650Z\",\"requestId\":\"req_x\","
        "\"message\":{\"id\":\"msg_x\",\"model\":\"m\",\"usage\":{\"input_tokens\":3,\"output_tokens\":1093}}}\n"
        "{\"type\":\"assistant\",\"timestamp\":\"2026-03-11T02:40:21.204Z\",\"requestId\":\"req_x\","
        "\"message\":{\"id\":\"msg_x\",\"model\":\"m\",\"usage\":{\"input_tokens\":3,\"output_tokens\":2}}}\n";
    auto deduped = burndot::dedup_claude(burndot::parse_claude_jsonl(reversed, "", "a.jsonl", 0).records);
    CHECK_EQ(deduped.size(), 1u);
    CHECK_EQ(deduped[0].output_tokens, 1093);
}

TEST(claude_dedup_falls_back_to_message_id_without_request_id) {
    const char* text =
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:00Z\",\"sessionId\":\"s\","
        "\"message\":{\"id\":\"msg_only\",\"model\":\"m\",\"usage\":{\"input_tokens\":1,\"output_tokens\":1}}}\n"
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:01Z\",\"sessionId\":\"s\","
        "\"message\":{\"id\":\"msg_only\",\"model\":\"m\",\"usage\":{\"input_tokens\":1,\"output_tokens\":4}}}\n";
    auto deduped = burndot::dedup_claude(burndot::parse_claude_jsonl(text, "", "a.jsonl", 0).records);
    CHECK_EQ(deduped.size(), 1u);
    CHECK_EQ(deduped[0].output_tokens, 4);
    CHECK_EQ(deduped[0].dedup_key, "msg_only");
}

TEST(claude_entries_without_an_id_are_not_deduped) {
    const char* text =
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:00Z\","
        "\"message\":{\"model\":\"m\",\"usage\":{\"input_tokens\":2,\"output_tokens\":2}}}\n"
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:01Z\","
        "\"message\":{\"model\":\"m\",\"usage\":{\"input_tokens\":2,\"output_tokens\":2}}}\n";
    auto deduped = burndot::dedup_claude(burndot::parse_claude_jsonl(text, "", "a.jsonl", 0).records);
    CHECK_EQ(deduped.size(), 2u);
    CHECK(deduped[0].dedup_key.empty());
}

TEST(claude_different_request_ids_both_count) {
    const char* text =
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:00Z\",\"requestId\":\"a\","
        "\"message\":{\"id\":\"msg\",\"model\":\"m\",\"usage\":{\"input_tokens\":1,\"output_tokens\":1}}}\n"
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:01Z\",\"requestId\":\"b\","
        "\"message\":{\"id\":\"msg\",\"model\":\"m\",\"usage\":{\"input_tokens\":1,\"output_tokens\":1}}}\n";
    auto deduped = burndot::dedup_claude(burndot::parse_claude_jsonl(text, "", "a.jsonl", 0).records);
    CHECK_EQ(deduped.size(), 2u);
}

TEST(claude_api_error_and_user_lines_are_skipped) {
    const char* text =
        "{\"type\":\"user\",\"timestamp\":\"2026-01-01T00:00:00Z\",\"message\":{\"role\":\"user\"}}\n"
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:01Z\",\"isApiErrorMessage\":true,"
        "\"message\":{\"id\":\"err\",\"model\":\"m\",\"usage\":{\"input_tokens\":9,\"output_tokens\":9}}}\n"
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:02Z\","
        "\"message\":{\"id\":\"ok\",\"model\":\"m\",\"usage\":{\"input_tokens\":4,\"output_tokens\":5}}}\n";
    auto parsed = burndot::parse_claude_jsonl(text, "proj", "a.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].input_tokens, 4);
    CHECK_EQ(parsed.records[0].project, "proj");
    CHECK_EQ(parsed.records[0].session_id, "a");
}

TEST(claude_cache_split_and_zero_cost_are_kept) {
    const char* text =
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-02T03:04:05Z\",\"costUSD\":0,"
        "\"message\":{\"id\":\"m1\",\"model\":\"claude-opus-4-20250514\",\"usage\":{"
        "\"input_tokens\":10,\"output_tokens\":2,\"cache_creation_input_tokens\":600,\"cache_read_input_tokens\":5,"
        "\"cache_creation\":{\"ephemeral_5m_input_tokens\":200,\"ephemeral_1h_input_tokens\":400}}}}\n";
    auto parsed = burndot::parse_claude_jsonl(text, "", "a.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK(parsed.records[0].stored_cost_usd.has_value());
    CHECK_NEAR(*parsed.records[0].stored_cost_usd, 0.0, 1e-12);
    CHECK_EQ(parsed.records[0].cache_creation_tokens, 600);
    CHECK_EQ(parsed.records[0].cache_creation_1h_tokens, 400);
    std::int64_t stamp = 0;
    CHECK(burndot::parse_timestamp_ms("2026-01-02T03:04:05Z", stamp));
    CHECK_EQ(parsed.records[0].timestamp_ms, stamp);
}

TEST(claude_missing_cost_is_absent_and_bad_lines_warn) {
    const char* text =
        "not json\n"
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:00Z\","
        "\"message\":{\"id\":\"m\",\"model\":\"m\",\"usage\":{\"input_tokens\":1,\"output_tokens\":1}}}\n";
    auto parsed = burndot::parse_claude_jsonl(text, "", "a.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK(!parsed.records[0].stored_cost_usd.has_value());
    CHECK_EQ(parsed.warnings.size(), 1u);
}

TEST(claude_offset_timestamp_and_discovery_skip_secrets) {
    std::int64_t utc = 0;
    std::int64_t offset = 0;
    CHECK(burndot::parse_timestamp_ms("2026-01-01T08:00:00+09:00", offset));
    CHECK(burndot::parse_timestamp_ms("2025-12-31T23:00:00Z", utc));
    CHECK_EQ(offset, utc);

    auto root = scratch("claude-discover");
    write_file(root / "projects" / "alpha" / "sess.jsonl",
               "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:00Z\","
               "\"message\":{\"id\":\"m\",\"model\":\"m\",\"usage\":{\"input_tokens\":1,\"output_tokens\":1}}}\n");
    write_file(root / "projects" / "alpha" / "auth.json", "{\"api_key\":\"super-secret\"}\n");
    write_file(root / "projects" / "alpha" / ".credentials.json", "{\"token\":\"secret\"}\n");
    write_file(root / "projects" / "alpha" / "cookies.txt", "secret=1\n");
    std::filesystem::permissions(root / "projects" / "alpha" / "auth.json", std::filesystem::perms::none);
    auto link = root / "projects" / "alpha" / "linked.jsonl";
    std::filesystem::create_symlink(root / "projects" / "alpha" / "auth.json", link);

    burndot::DiscoverOptions options;
    options.home = root / "nope";
    options.roots_of(burndot::Source::Claude) = {root};
    options.set_loaded(burndot::Source::Codex, false);
    options.set_loaded(burndot::Source::Grok, false);
    auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 1u);
    CHECK_EQ(found.files[0].project, "alpha");
    auto loaded = burndot::parse_log_file(found.files[0]);
    CHECK_EQ(loaded.records.size(), 1u);
    std::filesystem::permissions(root / "projects" / "alpha" / "auth.json", std::filesystem::perms::owner_all);
    std::filesystem::remove_all(root);
}
