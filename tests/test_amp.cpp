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

// A current thread: usage on each assistant message.
constexpr const char* kMessagesThread =
    R"({"id":"T-alice","messages":[)"
    R"({"role":"user","messageId":9,"content":[{"type":"text","text":"hi"}]},)"
    R"({"role":"assistant","messageId":10,"timestamp":"2026-11-20T01:00:00Z","model":"gpt-5",)"
    R"("usage":{"inputTokens":10,"outputTokens":178,"cacheCreationInputTokens":986,"cacheReadInputTokens":11372}},)"
    R"({"role":"assistant","messageId":"m11","usage":{"model":"claude-haiku-4-5","totalTokens":345,)"
    R"("timestamp":"2026-11-21T23:59:59Z"}},)"
    R"({"role":"assistant","messageId":12,"usage":{"inputTokens":0,"outputTokens":0}}]})";

// An older thread: a usage ledger, and the cache counts on the messages it points to.
constexpr const char* kLedgerThread =
    R"({"id":"T-ledger","usageLedger":{"events":[)"
    R"({"id":"e1","timestamp":"2026-11-20T02:00:00Z","model":"claude-sonnet-4-5","tokens":{"input":1200,"output":340},)"
    R"("toMessageId":1},)"
    R"({"id":"e2","timestamp":"2026-11-20T03:00:00Z","model":"gpt-5","tokens":{"input":100,"output":10,"total":12210},)"
    R"("toMessageId":2}]},)"
    R"("messages":[{"role":"user","content":"hi"},)"
    R"({"role":"assistant","messageId":1,"usage":{"cacheCreationInputTokens":500,"cacheReadInputTokens":7000}},)"
    R"({"role":"assistant","messageId":2,"usage":{"inputTokens":100,"outputTokens":10,"cacheReadInputTokens":12000}}]})";

}  // namespace

TEST(amp_reads_usage_on_assistant_messages) {
    const auto parsed = burndot::parse_amp_thread(kMessagesThread, "T-file", "/home/alice/T-alice.json", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 2u);
    const auto& first = parsed.records[0];
    CHECK(first.source == burndot::Source::Amp);
    CHECK_EQ(first.session_id, "T-alice");
    CHECK_EQ(first.model, "gpt-5");
    CHECK_EQ(first.timestamp_ms, stamp("2026-11-20T01:00:00Z"));
    CHECK_EQ(first.input_tokens, 10);
    CHECK_EQ(first.output_tokens, 178);
    CHECK_EQ(first.cache_creation_tokens, 986);
    CHECK_EQ(first.cache_read_tokens, 11372);
    CHECK_EQ(first.dedup_key, "amp:T-alice:10");
    // Model and time on the usage object; only a total, kept as unexplained.
    const auto& second = parsed.records[1];
    CHECK_EQ(second.model, "claude-haiku-4-5");
    CHECK_EQ(second.timestamp_ms, stamp("2026-11-21T23:59:59Z"));
    CHECK_EQ(second.input_tokens, 0);
    CHECK_EQ(second.unexplained_tokens, 345);
    CHECK_EQ(second.dedup_key, "amp:T-alice:m11");
}

TEST(amp_reads_a_ledger_once_with_cache_from_its_messages) {
    const auto parsed = burndot::parse_amp_thread(kLedgerThread, "T-file", "/home/alice/T-ledger.json", 7);
    CHECK(parsed.warnings.empty());
    // The messages' own usage describes the same calls and is not counted again.
    CHECK_EQ(parsed.records.size(), 2u);
    CHECK_EQ(parsed.records[0].model, "claude-sonnet-4-5");
    CHECK_EQ(parsed.records[0].input_tokens, 1200);
    CHECK_EQ(parsed.records[0].cache_creation_tokens, 500);
    CHECK_EQ(parsed.records[0].cache_read_tokens, 7000);
    CHECK_EQ(parsed.records[0].dedup_key, "amp:T-ledger:e1");
    CHECK_EQ(parsed.records[1].cache_read_tokens, 12000);
    CHECK_EQ(parsed.records[1].unexplained_tokens, 100);
}

TEST(amp_rejects_bad_counts_and_a_torn_thread) {
    const auto bad = burndot::parse_amp_thread(
        R"({"id":"T-a","messages":[{"role":"assistant","messageId":1,"usage":{"inputTokens":1.5}},)"
        R"({"role":"assistant","messageId":2,"usage":{"inputTokens":5}}]})",
        "T-a", "/home/alice/T-a.json", 7);
    CHECK_EQ(bad.records.size(), 1u);
    CHECK_EQ(bad.records[0].model, "unknown");
    CHECK_EQ(bad.records[0].timestamp_ms, 7);
    CHECK_EQ(bad.warnings.size(), 1u);
    CHECK(bad.warnings[0].message == "Message 1: unsupported token count");

    // A thread caught half written is not read; the next scan tries again.
    const auto torn = burndot::parse_amp_thread(R"({"id":"T-a","messages":[{"role")", "T-a", "/home/alice/T-a.json", 7);
    CHECK(torn.records.empty());
    CHECK(torn.unread);
    CHECK_EQ(torn.warnings.size(), 1u);

    // No id: the file name is the thread.
    const auto unnamed = burndot::parse_amp_thread(R"({"messages":[{"role":"assistant","usage":{"inputTokens":5}}]})",
                                                   "T-file", "/home/alice/T-file.json", 7);
    CHECK_EQ(unnamed.records.size(), 1u);
    CHECK_EQ(unnamed.records[0].session_id, "T-file");
    CHECK(unnamed.records[0].dedup_key.empty());
}

TEST(amp_discovery_reads_only_thread_files_and_counts_a_copy_once) {
    const auto home = scratch("amp-home");
    const auto data = home / ".local" / "share" / "amp";
    write_file(data / "threads" / "T-alice.json", kMessagesThread);
    write_file(data / "threads" / "T-ledger.json", kLedgerThread);
    // Not threads: Amp's settings and secrets, other files, a nested copy.
    write_file(data / "secrets.json", "{\"apiKey\":\"synthetic\"}");
    write_file(data / "settings.json", "{}");
    write_file(data / "threads" / "index.json", kMessagesThread);
    write_file(data / "threads" / "old" / "T-alice.json", kMessagesThread);
    // A second root with a copy of the same thread.
    write_file(home / "backup" / "threads" / "T-alice.json", kMessagesThread);

    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Amp);
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 2u);
    for (const auto& file : found.files) {
        CHECK(file.source == burndot::Source::Amp);
        CHECK(burndot::parse_log_file(file).warnings.empty());
    }

    // AMP_DATA_DIR replaces the default; each root may be a data folder or its threads folder.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Amp, 0) =
        burndot::path_to_utf8(data) + "," + burndot::path_to_utf8(home / "backup" / "threads");
    const auto both = burndot::discover_logs(custom);
    CHECK_EQ(both.files.size(), 3u);
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : both.files) {
        auto parsed = burndot::parse_log_file(file);
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    CHECK_EQ(rows.size(), 6u);
    rows = burndot::dedup_amp(std::move(rows));
    CHECK_EQ(rows.size(), 4u);
    custom.env_of(burndot::Source::Amp, 0) = burndot::path_to_utf8(home / "missing");
    const auto none = burndot::discover_logs(custom);
    CHECK(none.files.empty());
    CHECK_EQ(none.searched.size(), 1u);
    std::filesystem::remove_all(home);
}

TEST(amp_counts_a_message_whose_credits_are_a_fraction) {
    const auto parsed = burndot::parse_amp_thread(
        R"({"id":"T-a","messages":[{"role":"assistant","messageId":1,"model":"gpt-5",)"
        R"("usage":{"inputTokens":10,"outputTokens":178,"cacheReadInputTokens":11372,"credits":0.75}}]})",
        "T-a", "/home/alice/T-a.json", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].cache_read_tokens, 11372);
    // The ledger's cache join reads the same usage objects.
    const auto ledger = burndot::parse_amp_thread(
        R"({"id":"T-b","usageLedger":{"events":[{"id":"e1","model":"gpt-5","credits":1.25,)"
        R"("tokens":{"input":5,"output":1},"toMessageId":1}]},)"
        R"("messages":[{"role":"assistant","messageId":1,"usage":{"cacheReadInputTokens":700,"credits":0.5}}]})",
        "T-b", "/home/alice/T-b.json", 7);
    CHECK(ledger.warnings.empty());
    CHECK_EQ(ledger.records.size(), 1u);
    CHECK_EQ(ledger.records[0].cache_read_tokens, 700);
}
