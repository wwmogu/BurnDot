#include "test_runner.hpp"

#include "burndot/burndot.hpp"

#include "zstd.h"

#include <filesystem>
#include <fstream>
#include <vector>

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

void write_zstd(const std::filesystem::path& path, const std::string& body) {
    std::filesystem::create_directories(path.parent_path());
    const std::size_t bound = ZSTD_compressBound(body.size());
    std::vector<char> compressed(bound);
    const std::size_t size = ZSTD_compress(compressed.data(), bound, body.data(), body.size(), 3);
    CHECK(!ZSTD_isError(size));
    std::ofstream output(path, std::ios::binary);
    output.write(compressed.data(), static_cast<std::streamsize>(size));
}

burndot::UsageRecord codex_event(const std::string& session, const std::string& model, std::int64_t ts, int input,
                                    int cached, int output, int total, int sequence) {
    burndot::UsageRecord record;
    record.source = burndot::Source::Codex;
    record.session_id = session;
    record.model = model;
    record.timestamp_ms = ts;
    record.input_tokens = input - cached;
    record.cache_read_tokens = cached;
    record.output_tokens = output;
    record.sequence = sequence;
    record.fingerprint = model + "|" + std::to_string(input) + "|" + std::to_string(cached) + "|" +
                         std::to_string(output) + "|0|" + std::to_string(total);
    record.verbatim_key = std::to_string(ts) + "|" + record.fingerprint;
    return record;
}

}  // namespace

TEST(codex_cached_tokens_are_split_when_they_are_inside_input) {
    const char* text =
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"session_meta\",\"payload\":{\"id\":\"thread-1\"}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:01Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\",\"info\":"
        "{"
        "\"model\":\"gpt-5\",\"last_token_usage\":{\"input_tokens\":100,\"cached_input_tokens\":40,\"output_tokens\":"
        "10,"
        "\"reasoning_output_tokens\":4,\"total_tokens\":110}}}}\n";
    auto parsed = burndot::parse_codex_jsonl(text, "thread-1.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].input_tokens, 60);
    CHECK_EQ(parsed.records[0].cache_read_tokens, 40);
    CHECK_EQ(parsed.records[0].output_tokens, 10);
    CHECK_EQ(parsed.records[0].reasoning_tokens, 4);
    CHECK_EQ(parsed.records[0].session_id, "thread-1");
    CHECK_EQ(parsed.records[0].model, "gpt-5");
}

TEST(codex_cached_tokens_stay_separate_when_the_total_includes_them) {
    const char* text =
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\",\"info\":"
        "{"
        "\"model\":\"gpt-5\",\"last_token_usage\":{\"input_tokens\":60,\"cached_input_tokens\":40,\"output_tokens\":10,"
        "\"total_tokens\":110}}}}\n";
    auto parsed = burndot::parse_codex_jsonl(text, "t.jsonl", 0);
    CHECK_EQ(parsed.records[0].input_tokens, 60);
    CHECK_EQ(parsed.records[0].cache_read_tokens, 40);
}

TEST(codex_uses_the_delta_not_the_cumulative_total) {
    const char* text =
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\",\"info\":"
        "{"
        "\"model\":\"gpt-5\",\"total_token_usage\":{\"input_tokens\":1000,\"output_tokens\":100,\"total_tokens\":1100},"
        "\"last_token_usage\":{\"input_tokens\":10,\"output_tokens\":2,\"total_tokens\":12}}}}\n";
    auto parsed = burndot::parse_codex_jsonl(text, "t.jsonl", 0);
    CHECK_EQ(parsed.records[0].input_tokens, 10);
    CHECK_EQ(parsed.records[0].output_tokens, 2);
}

TEST(codex_missing_model_falls_back_and_auto_review_keeps_its_name) {
    const char* missing =
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\",\"info\":"
        "{"
        "\"last_token_usage\":{\"input_tokens\":1,\"output_tokens\":1,\"total_tokens\":2}}}}\n";
    auto parsed = burndot::parse_codex_jsonl(missing, "t.jsonl", 0);
    CHECK_EQ(parsed.records[0].model, "gpt-5");
    CHECK(parsed.records[0].model_fallback);
    const char* review =
        "{\"timestamp\":\"2026-08-01T00:00:00Z\",\"type\":\"turn_context\",\"payload\":{\"model\":\"codex-auto-"
        "review\"}}\n"
        "{\"timestamp\":\"2026-08-01T00:00:01Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\",\"info\":"
        "{"
        "\"last_token_usage\":{\"input_tokens\":1,\"output_tokens\":1,\"total_tokens\":2}}}}\n";
    auto reviewed = burndot::parse_codex_jsonl(review, "t.jsonl", 0);
    CHECK_EQ(reviewed.records[0].model, "codex-auto-review");
    CHECK(reviewed.records[0].model_fallback);
}

TEST(codex_verbatim_duplicates_collapse_but_different_times_do_not) {
    auto first = codex_event("s", "gpt-5", 1000, 10, 0, 2, 12, 1);
    auto copy = first;
    copy.sequence = 2;
    auto later = codex_event("s", "gpt-5", 2000, 10, 0, 2, 12, 3);
    std::vector<burndot::Warning> warnings;
    auto deduped = burndot::dedup_codex({first, copy, later}, warnings);
    CHECK_EQ(deduped.size(), 2u);
}

TEST(codex_fork_replay_strips_a_parent_prefix_and_warns_when_the_parent_is_missing) {
    auto parent_a = codex_event("parent", "gpt-5", 1000, 10, 2, 3, 13, 1);
    auto parent_b = codex_event("parent", "gpt-5", 2000, 20, 0, 4, 24, 2);
    auto child_a = codex_event("child", "gpt-5", 9000, 10, 2, 3, 13, 1);
    auto child_b = codex_event("child", "gpt-5", 9001, 20, 0, 4, 24, 2);
    auto child_new = codex_event("child", "gpt-5", 9002, 5, 0, 1, 6, 3);
    child_a.parent_session_id = "parent";
    child_b.parent_session_id = "parent";
    child_new.parent_session_id = "parent";
    std::vector<burndot::Warning> warnings;
    auto deduped = burndot::dedup_codex({child_new, child_a, parent_b, parent_a, child_b}, warnings);
    CHECK_EQ(deduped.size(), 3u);
    int child_count = 0;
    for (const auto& record : deduped) {
        if (record.session_id == "child") {
            ++child_count;
            CHECK_EQ(record.output_tokens, 1);
        }
    }
    CHECK_EQ(child_count, 1);

    warnings.clear();
    auto orphan = child_new;
    orphan.parent_session_id = "gone";
    auto counted = burndot::dedup_codex({orphan}, warnings);
    CHECK_EQ(counted.size(), 1u);
    CHECK_EQ(warnings.size(), 1u);
}

TEST(codex_thread_spawn_and_compaction_and_speed_tier) {
    const char* text =
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"session_meta\",\"payload\":{\"id\":\"child\"}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:01Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"thread_spawn\","
        "\"thread_id\":\"child\",\"parent_thread_id\":\"parent\"}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:02Z\",\"type\":\"thread_settings_applied\",\"payload\":{\"service_tier\":"
        "\"priority\"}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:03Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\",\"info\":"
        "{"
        "\"model\":\"gpt-5\",\"last_token_usage\":{\"input_tokens\":8,\"output_tokens\":2,\"total_tokens\":10}}}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:04Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"context_compacted\","
        "\"info\":{"
        "\"model\":\"gpt-5\",\"last_token_usage\":{\"input_tokens\":8,\"output_tokens\":2,\"total_tokens\":10}}}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:05Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\",\"info\":"
        "{"
        "\"last_token_usage\":{\"input_tokens\":0,\"output_tokens\":0,\"total_tokens\":0}}}}\n";
    auto parsed = burndot::parse_codex_jsonl(text, "child.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].parent_session_id, "parent");
    CHECK_EQ(parsed.records[0].speed_tier, "fast");
    CHECK_EQ(parsed.records[0].input_tokens, 8);
}

TEST(codex_prefers_plain_jsonl_over_zst_and_sessions_over_archive) {
    auto root = scratch("codex-discover");
    const char* live =
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\","
        "\"info\":{\"model\":\"gpt-5\",\"last_token_usage\":{\"input_tokens\":7,\"output_tokens\":1,\"total_tokens\":8}"
        "}}}\n";
    const char* archived =
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\","
        "\"info\":{\"model\":\"gpt-5\",\"last_token_usage\":{\"input_tokens\":99,\"output_tokens\":1,\"total_tokens\":"
        "100}}}}\n";
    write_file(root / "sessions" / "2026" / "04" / "01" / "rollout.jsonl", live);
    write_zstd(root / "sessions" / "2026" / "04" / "01" / "rollout.jsonl.zst", archived);
    write_zstd(root / "archived_sessions" / "2026" / "04" / "01" / "rollout.jsonl.zst", archived);
    write_zstd(root / "archived_sessions" / "2026" / "04" / "01" / "only-archive.jsonl.zst", archived);
    write_file(root / "config.toml", "model_provider = \"secret\"\n");

    burndot::DiscoverOptions options;
    options.codex_roots = {root};
    options.load_claude = false;
    options.load_grok = false;
    auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 2u);
    int live_tokens = 0;
    int archive_tokens = 0;
    for (const auto& file : found.files) {
        auto parsed = burndot::parse_log_file(file);
        CHECK_EQ(parsed.records.size(), 1u);
        if (file.path.filename() == "rollout.jsonl")
            live_tokens = static_cast<int>(parsed.records[0].input_tokens);
        else
            archive_tokens = static_cast<int>(parsed.records[0].input_tokens);
    }
    CHECK_EQ(live_tokens, 7);
    CHECK_EQ(archive_tokens, 99);
    std::filesystem::remove_all(root);
}

TEST(grok_accepts_numeric_timestamps_in_seconds_or_milliseconds) {
    const char* millis =
        "{\"params\":{\"update\":{\"sessionUpdate\":\"turn_completed\",\"turnId\":\"t\",\"timestamp\":1714521600000,"
        "\"modelUsage\":{\"grok-4.5\":{\"inputTokens\":3,\"outputTokens\":1}}}}}\n";
    const char* seconds =
        "{\"params\":{\"update\":{\"sessionUpdate\":\"turn_completed\",\"turnId\":\"t\",\"timestamp\":1714521600,"
        "\"modelUsage\":{\"grok-4.5\":{\"inputTokens\":4,\"outputTokens\":1}}}}}\n";
    const char* digits =
        "{\"params\":{\"update\":{\"sessionUpdate\":\"turn_completed\",\"turnId\":\"t\",\"timestamp\":\"1714521600\","
        "\"modelUsage\":{\"grok-4.5\":{\"inputTokens\":5,\"outputTokens\":1}}}}}\n";
    auto from_ms = burndot::parse_grok_jsonl(millis, "sess", "updates.jsonl", 0);
    auto from_sec = burndot::parse_grok_jsonl(seconds, "sess", "updates.jsonl", 0);
    auto from_text = burndot::parse_grok_jsonl(digits, "sess", "updates.jsonl", 0);
    CHECK_EQ(from_ms.records.size(), 1u);
    CHECK_EQ(from_sec.records.size(), 1u);
    CHECK_EQ(from_text.records.size(), 1u);
    CHECK_EQ(from_ms.records[0].timestamp_ms, 1714521600000LL);
    CHECK_EQ(from_sec.records[0].timestamp_ms, 1714521600000LL);
    CHECK_EQ(from_text.records[0].timestamp_ms, 1714521600000LL);
    std::int64_t parsed = 0;
    CHECK(burndot::parse_timestamp_ms("1714521600000", parsed));
    CHECK_EQ(parsed, 1714521600000LL);
}

TEST(grok_counts_only_completed_turns_and_converts_ticks) {
    const char* text =
        "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{\"update\":{"
        "\"sessionUpdate\":\"turn_started\",\"turnId\":\"t1\"}}}\n"
        "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{\"update\":{"
        "\"sessionUpdate\":\"turn_completed\",\"turnId\":\"t1\",\"timestamp\":\"2026-05-01T00:00:00Z\","
        "\"costUsdTicks\":15000000000,\"modelUsage\":{"
        "\"grok-4.5\":{\"inputTokens\":100,\"outputTokens\":20,\"cachedReadTokens\":30,\"cacheCreationTokens\":10,"
        "\"reasoningTokens\":5,\"costUsdTicks\":10000000000},"
        "\"grok-4.6\":{\"inputTokens\":8,\"outputTokens\":2,\"costUsdTicks\":5000000000}}}}}\n"
        "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{\"update\":{"
        "\"sessionUpdate\":\"turn_completed\",\"turnId\":\"t1\",\"timestamp\":\"2026-05-01T00:00:01Z\","
        "\"modelUsage\":{\"grok-4.5\":{\"inputTokens\":100,\"outputTokens\":40,\"cachedReadTokens\":30,"
        "\"cacheCreationTokens\":10,\"costUsdTicks\":10000000000}}}}}\n";
    auto parsed = burndot::parse_grok_jsonl(text, "/tmp/sess/updates.jsonl", "sess", 0);
    CHECK_EQ(parsed.records.size(), 3u);
    auto deduped = burndot::dedup_grok(std::move(parsed.records));
    CHECK_EQ(deduped.size(), 2u);
    const burndot::UsageRecord* grok45 = nullptr;
    const burndot::UsageRecord* grok46 = nullptr;
    for (const auto& record : deduped) {
        if (record.model == "grok-4.5") grok45 = &record;
        if (record.model == "grok-4.6") grok46 = &record;
    }
    CHECK(grok45 && grok46);
    CHECK_EQ(grok45->output_tokens, 40);
    CHECK_EQ(grok45->input_tokens, 60);
    CHECK_EQ(grok45->cache_read_tokens, 30);
    CHECK_EQ(grok45->cache_creation_tokens, 10);
    CHECK_NEAR(*grok45->stored_cost_usd, 1.0, 1e-9);
    CHECK_NEAR(*grok46->stored_cost_usd, 0.5, 1e-9);
}

TEST(grok_resume_copy_collapses_and_discovery_reads_updates_only) {
    const char* line =
        "{\"params\":{\"update\":{\"sessionUpdate\":\"turn_completed\",\"timestamp\":\"2026-05-02T00:00:00Z\","
        "\"usage\":{\"inputTokens\":12,\"outputTokens\":3,\"cachedReadTokens\":2},\"costUsdTicks\":0}}}\n";
    auto first = burndot::parse_grok_jsonl(line, "/a/updates.jsonl", "a", 0);
    auto second = burndot::parse_grok_jsonl(line, "/b/updates.jsonl", "b", 0);
    std::vector<burndot::UsageRecord> mixed;
    mixed.insert(mixed.end(), first.records.begin(), first.records.end());
    mixed.insert(mixed.end(), second.records.begin(), second.records.end());
    auto deduped = burndot::dedup_grok(std::move(mixed));
    CHECK_EQ(deduped.size(), 1u);
    CHECK_NEAR(*deduped[0].stored_cost_usd, 0.0, 1e-12);
    CHECK_EQ(deduped[0].input_tokens, 10);
    CHECK_EQ(deduped[0].cache_read_tokens, 2);

    auto root = scratch("grok-discover");
    write_file(root / "sessions" / "abc" / "updates.jsonl", line);
    write_file(root / "logs" / "unified.jsonl", line);
    write_file(root / "sessions" / "abc" / "auth.json", "{\"token\":\"no\"}\n");
    burndot::DiscoverOptions options;
    options.grok_roots = {root};
    options.load_claude = false;
    options.load_codex = false;
    auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 1u);
    CHECK_EQ(found.files[0].session_id, "abc");
    std::filesystem::remove_all(root);
}
