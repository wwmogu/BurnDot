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

constexpr const char* kSettings =
    R"({"model":"custom:Claude-Sonnet-4-5-[Anthropic]","providerLock":"anthropic",)"
    R"("providerLockTimestamp":"2026-11-20T01:00:00.000Z","autonomyMode":"auto-low",)"
    R"("tokenUsage":{"inputTokens":1000,"outputTokens":200,"cacheCreationTokens":300,"cacheReadTokens":4000,)"
    R"("thinkingTokens":60,"totalTokens":5600}})";

}  // namespace

TEST(droid_reads_a_session_total_from_its_settings_file) {
    const auto parsed =
        burndot::parse_droid_settings(kSettings, "s1", "-home-alice-acme", "/home/alice/s1.settings.json", 7);
    CHECK(parsed.warnings.empty());
    CHECK_EQ(parsed.records.size(), 1u);
    const auto& record = parsed.records[0];
    CHECK(record.source == burndot::Source::Droid);
    CHECK_EQ(record.session_id, "s1");
    CHECK_EQ(record.project, "-home-alice-acme");
    CHECK_EQ(record.model, "Claude-Sonnet-4-5");
    CHECK_EQ(record.timestamp_ms, stamp("2026-11-20T01:00:00Z"));
    CHECK_EQ(record.input_tokens, 1000);
    // Thinking is on top of the output count and billed as output.
    CHECK_EQ(record.output_tokens, 260);
    CHECK_EQ(record.reasoning_tokens, 60);
    CHECK_EQ(record.cache_creation_tokens, 300);
    CHECK_EQ(record.cache_read_tokens, 4000);
    CHECK_EQ(record.unexplained_tokens, 40);
    CHECK_EQ(record.dedup_key, "droid:s1");
}

TEST(droid_flags_a_missing_model_and_skips_bad_or_torn_files) {
    // No model and no lock time: "unknown" (flagged, never read from the conversation), dated by the file.
    const auto bare = burndot::parse_droid_settings(R"({"model":"  ","tokenUsage":{"totalTokens":345}})", "s2", "",
                                                    "/home/alice/s2.settings.json", 7);
    CHECK_EQ(bare.records.size(), 1u);
    CHECK_EQ(bare.records[0].model, "unknown");
    CHECK_EQ(bare.records[0].timestamp_ms, 7);
    CHECK_EQ(bare.records[0].input_tokens, 0);
    CHECK_EQ(bare.records[0].unexplained_tokens, 345);

    // No usage yet, or only zeros: nothing.
    CHECK(burndot::parse_droid_settings(R"({"model":"gpt-5"})", "s3", "", "p", 7).records.empty());
    const auto zero = burndot::parse_droid_settings(R"({"tokenUsage":{"inputTokens":0}})", "s3", "", "p", 7);
    CHECK(zero.records.empty());
    CHECK(zero.warnings.empty());

    const auto bad = burndot::parse_droid_settings(R"({"tokenUsage":{"inputTokens":1.5}})", "s4", "", "p", 7);
    CHECK(bad.records.empty());
    CHECK_EQ(bad.warnings.size(), 1u);

    // Caught half written: not read, so the next scan tries again.
    const auto torn = burndot::parse_droid_settings(R"({"tokenUsage":{"input)", "s5", "", "p", 7);
    CHECK(torn.records.empty());
    CHECK(torn.unread);
    const auto empty = burndot::parse_droid_settings("", "s5", "", "p", 7);
    CHECK(empty.unread);
}

TEST(droid_discovery_lists_only_settings_files_and_counts_a_session_once) {
    const auto home = scratch("droid-home");
    const auto sessions = home / ".factory" / "sessions";
    write_file(sessions / "-home-alice-acme" / "s1.settings.json", kSettings);
    write_file(sessions / "-home-alice-acme" / "s1.jsonl", R"({"type":"session_start","id":"s1"})");
    // An older copy of the same session in another folder: the later one counts.
    write_file(sessions / "archive" / "s1.settings.json",
               R"({"providerLockTimestamp":"2026-11-19T01:00:00Z","tokenUsage":{"inputTokens":9999}})");
    write_file(sessions / "s6.settings.json",
               R"({"model":"gpt-5","providerLockTimestamp":"2026-11-21T01:00:00Z","tokenUsage":{"inputTokens":5}})");
    write_file(home / ".factory" / "settings.json", "{}");
    write_file(home / ".factory" / "auth.json", "{}");

    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Droid);
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 3u);
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        CHECK(file.source == burndot::Source::Droid);
        auto parsed = burndot::parse_log_file(file);
        CHECK(parsed.warnings.empty());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    rows = burndot::dedup_droid(std::move(rows));
    CHECK_EQ(rows.size(), 2u);
    for (const auto& row : rows) {
        if (row.session_id == "s1") {
            CHECK_EQ(row.input_tokens, 1000);
            CHECK_EQ(row.project, "-home-alice-acme");
        } else {
            CHECK_EQ(row.session_id, "s6");
            CHECK(row.project.empty());
        }
    }

    // DROID_SESSIONS_DIR replaces the default; a root may be the sessions folder or .factory above it.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Droid, 0) = burndot::path_to_utf8(home / ".factory");
    CHECK_EQ(burndot::discover_logs(custom).files.size(), 3u);
    custom.env_of(burndot::Source::Droid, 0) = burndot::path_to_utf8(home / "missing");
    const auto none = burndot::discover_logs(custom);
    CHECK(none.files.empty());
    CHECK_EQ(none.searched.size(), 1u);
    std::filesystem::remove_all(home);
}
