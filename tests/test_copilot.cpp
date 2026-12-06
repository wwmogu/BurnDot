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

std::string receipt(const char* id, const char* time, const char* model, const char* counts, const char* source,
                    int sequence) {
    return std::string("{\"type\":\"session.usage_record\",\"id\":\"") + id + "\",\"timestamp\":\"" + time +
           "\",\"data\":{\"usage\":{\"model\":\"" + model + "\"," + counts + ",\"apiCallId\":\"call-" + id +
           "\",\"accounting\":{\"sourceSessionId\":\"" + source + "\",\"sequence\":" + std::to_string(sequence) +
           "}}}}\n";
}

std::string shutdown(const char* id, const char* time, const char* metrics) {
    return std::string("{\"type\":\"session.shutdown\",\"id\":\"") + id + "\",\"timestamp\":\"" + time +
           "\",\"data\":{\"modelMetrics\":" + metrics + "}}\n";
}

// A current session: a prompt and a reply (never read), two receipts, and shutdown totals that repeat them.
std::string session_with_receipts() {
    return std::string("{\"type\":\"session.start\",\"id\":\"e1\",\"timestamp\":\"2026-11-20T01:00:00Z\",") +
           "\"data\":{\"sessionId\":\"sess-a\"}}\n" +
           "{\"type\":\"user.message\",\"id\":\"e2\",\"timestamp\":\"2026-11-20T01:00:01Z\","
           "\"data\":{\"content\":\"secret prompt\"}}\n" +
           receipt("e3", "2026-11-20T01:00:05Z", "claude-sonnet-4.5",
                   "\"inputTokens\":1500,\"outputTokens\":120,\"cacheReadTokens\":1000,\"cacheWriteTokens\":200,"
                   "\"reasoningTokens\":30",
                   "sess-a", 1) +
           "{\"type\":\"assistant.message\",\"id\":\"e4\",\"timestamp\":\"2026-11-20T01:00:06Z\","
           "\"data\":{\"content\":\"reply mentioning session.usage_record\"}}\n" +
           receipt("e5", "2026-11-20T01:01:00Z", "gpt-5.2", "\"inputTokens\":400,\"outputTokens\":50", "sess-a", 2) +
           shutdown("e6", "2026-11-20T01:02:00Z",
                    "{\"claude-sonnet-4.5\":{\"requests\":{\"count\":1},\"usage\":{\"inputTokens\":1500,"
                    "\"outputTokens\":120}},\"gpt-5.2\":{\"usage\":{\"inputTokens\":400,\"outputTokens\":50}}}");
}

}  // namespace

TEST(copilot_counts_receipts_and_ignores_shutdown_totals_beside_them) {
    const auto parsed = burndot::parse_copilot_events(session_with_receipts(), "sess-a", "/home/alice/events.jsonl", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 2u);
    const auto& first = parsed.records[0];
    CHECK(first.source == burndot::Source::Copilot);
    CHECK_EQ(first.session_id, "sess-a");
    // Copilot's dotted Claude names become the price table's, and the input count includes both cache parts.
    CHECK_EQ(first.model, "claude-sonnet-4-5");
    CHECK_EQ(first.input_tokens, 300);
    CHECK_EQ(first.cache_read_tokens, 1000);
    CHECK_EQ(first.cache_creation_tokens, 200);
    CHECK_EQ(first.output_tokens, 120);
    CHECK_EQ(first.reasoning_tokens, 30);
    CHECK_EQ(first.timestamp_ms, stamp("2026-11-20T01:00:05Z"));
    CHECK_EQ(first.dedup_key, "receipt:sess-a:1");
    CHECK_EQ(parsed.records[1].model, "gpt-5.2");
    CHECK_EQ(parsed.records[1].input_tokens, 400);
}

TEST(copilot_uses_shutdown_totals_when_a_session_has_no_receipts) {
    const std::string text =
        shutdown("e1", "2026-11-21T00:10:00Z",
                 "{\"claude-opus-4.7-1m-internal\":{\"usage\":{\"inputTokens\":900,\"outputTokens\":90,"
                 "\"cacheReadTokens\":600,\"reasoningTokens\":500}},\"gpt-5\":{\"usage\":{\"inputTokens\":0}}}") +
        // A resumed run ends with its own shutdown; each run's totals count.
        shutdown("e2", "2026-11-21T03:00:00Z", "{\"gpt-5\":{\"usage\":{\"inputTokens\":50,\"outputTokens\":5}}}") +
        // No timestamp and no id: the file time and the line number stand in.
        "{\"type\":\"session.shutdown\",\"data\":{\"modelMetrics\":{\"gpt-5\":{\"usage\":{\"inputTokens\":3}}}}}\n";
    const auto parsed = burndot::parse_copilot_events(text, "sess-b", "events.jsonl", 4321);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 3u);
    CHECK_EQ(parsed.records[0].model, "claude-opus-4-7");
    CHECK_EQ(parsed.records[0].input_tokens, 300);
    CHECK_EQ(parsed.records[0].cache_read_tokens, 600);
    CHECK_EQ(parsed.records[0].reasoning_tokens, 90);  // never more than the output it is part of
    CHECK_EQ(parsed.records[0].dedup_key, "sess-b:e1:claude-opus-4-7");
    CHECK_EQ(parsed.records[1].timestamp_ms, stamp("2026-11-21T03:00:00Z"));
    CHECK_EQ(parsed.records[2].timestamp_ms, 4321);
    CHECK_EQ(parsed.records[2].dedup_key, "sess-b:line3:gpt-5");
}

TEST(copilot_rejects_bad_counts_and_reports_a_torn_last_line) {
    const std::string text =
        receipt("e1", "2026-11-22T00:00:00Z", "gpt-5", "\"inputTokens\":1.5,\"outputTokens\":2", "s", 1) +
        receipt("e2", "2026-11-22T00:00:01Z", "", "\"inputTokens\":-4,\"outputTokens\":2", "s", 2) +
        "{\"type\":\"session.usage_record\",\"id\":\"e3\",\"data\":{\"usa";
    const auto parsed = burndot::parse_copilot_events(text, "s", "events.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].input_tokens, 0);  // a negative count reads as 0
    CHECK_EQ(parsed.records[0].output_tokens, 2);
    CHECK_EQ(parsed.records[0].model, "unknown");  // flagged, never free
    CHECK_EQ(parsed.warnings.size(), 2u);
    CHECK(parsed.warnings[0].kind == burndot::WarningKind::Skipped);  // the fractional count
    CHECK(parsed.warnings[1].kind == burndot::WarningKind::Skipped);  // the torn last line
}

TEST(copilot_discovery_reads_only_session_events_and_counts_a_copied_receipt_once) {
    const auto home = scratch("copilot");
    const auto copilot = home / ".copilot";
    write_file(copilot / "session-state" / "sess-a" / "events.jsonl", session_with_receipts());
    // A resumed session's file repeats sess-a's first receipt and adds its own.
    write_file(
        copilot / "session-state" / "sess-r" / "events.jsonl",
        receipt("x1", "2026-11-20T01:00:05Z", "claude-sonnet-4.5",
                "\"inputTokens\":1500,\"outputTokens\":120,\"cacheReadTokens\":1000,\"cacheWriteTokens\":200", "sess-a",
                1) +
            receipt("x2", "2026-11-20T05:00:00Z", "gpt-5.2", "\"inputTokens\":10,\"outputTokens\":1", "sess-r", 1));
    // Files that must never be listed: other session files, a nested copy, settings, sign-in, lock files.
    write_file(copilot / "session-state" / "sess-a" / "workspace.yaml", "cwd: /home/alice/acme\n");
    write_file(copilot / "session-state" / "sess-a" / "checkpoints" / "events.jsonl", session_with_receipts());
    write_file(copilot / "session-state" / ".session-operation-locks" / "sess-a.lock", "");
    write_file(copilot / "config.json", "{}");
    write_file(copilot / "history-session-state" / "old.json", "{}");
    write_file(copilot / "logs" / "process.log", "x\n");

    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry())
        options.set_loaded(spec.id, spec.id == burndot::Source::Copilot);
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 2u);
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        CHECK(file.source == burndot::Source::Copilot);
        CHECK(file.session_id == "sess-a" || file.session_id == "sess-r");
        auto parsed = burndot::parse_log_file(file);
        CHECK(parsed.warnings.empty());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    CHECK_EQ(rows.size(), 4u);
    rows = burndot::dedup_copilot(std::move(rows));
    CHECK_EQ(rows.size(), 3u);

    // COPILOT_HOME replaces the default; it may name the home or its session-state folder.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Copilot, 0) = burndot::path_to_utf8(copilot / "session-state");
    CHECK_EQ(burndot::discover_logs(custom).files.size(), 2u);
    custom.env_of(burndot::Source::Copilot, 0) = burndot::path_to_utf8(home / "missing");
    const auto none = burndot::discover_logs(custom);
    CHECK(none.files.empty());
    CHECK_EQ(none.searched.size(), 1u);
    std::filesystem::remove_all(home);
}

TEST(copilot_counts_a_receipt_whose_premium_cost_is_a_fraction) {
    // The cost beside the counts is a premium-request multiplier, not a token count.
    const std::string text = receipt("e1", "2026-11-22T00:00:00Z", "claude-haiku-4.5",
                                     "\"inputTokens\":300,\"outputTokens\":20,\"cost\":0.33", "s", 1);
    const auto parsed = burndot::parse_copilot_events(text, "s", "events.jsonl", 0);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].input_tokens, 300);
}
