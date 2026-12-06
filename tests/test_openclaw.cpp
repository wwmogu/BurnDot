#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/source.hpp"

#include "sqlite3.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

namespace {

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

void write(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::map<std::string, std::string> snapshot(const std::filesystem::path& dir) {
    std::map<std::string, std::string> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (!entry.is_regular_file()) continue;
        std::ifstream input(entry.path(), std::ios::binary);
        files[burndot::path_to_utf8(entry.path().filename())] =
            std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    }
    return files;
}

// One assistant message with usage, as OpenClaw writes it.
std::string usage_line(const char* id, long long ms, int input, int output, const char* cost, const char* model = "") {
    std::string line = std::string("{\"type\":\"message\",\"id\":\"") + id +
                       "\",\"message\":{\"role\":\"assistant\",\"content\":[{\"type\":\"text\",\"text\":\"secret\"}],";
    if (*model) line += std::string("\"model\":\"") + model + "\",";
    line += "\"timestamp\":" + std::to_string(ms) + ",\"usage\":{\"input\":" + std::to_string(input) +
            ",\"output\":" + std::to_string(output) +
            ",\"cacheRead\":100,\"cacheWrite\":0,\"totalTokens\":" + std::to_string(input + output + 100) +
            ",\"cost\":{\"total\":" + cost + "}}}}";
    return line;
}

const char* kModel = "{\"type\":\"model_change\",\"provider\":\"openai\",\"modelId\":\"gpt-5\"}";

std::vector<burndot::UsageRecord> read_all(const burndot::DiscoverResult& found,
                                           std::vector<burndot::Warning>& warnings) {
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        auto parsed = burndot::parse_log_file(file);
        warnings.insert(warnings.end(), parsed.warnings.begin(), parsed.warnings.end());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    return rows;
}

burndot::DiscoverOptions openclaw_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry())
        options.set_loaded(spec.id, spec.id == burndot::Source::OpenClaw);
    return options;
}

}  // namespace

TEST(openclaw_reads_transcripts_and_prefers_the_database_copy_of_an_event) {
    const auto home = scratch("openclaw-home");
    const auto root = home / ".openclaw";
    const auto sessions = root / "agents" / "main" / "sessions";
    // ses_a: a model change, two steps, a user line and a step written twice.
    write(sessions / "ses_a.jsonl",
          std::string(kModel) + "\n" +
              "{\"type\":\"message\",\"message\":{\"role\":\"user\",\"content\":\"secret\"}}\n" +
              usage_line("e1", 1795136401000, 10, 20, "0.01") + "\n" + usage_line("e2", 1795136402000, 30, 40, "0.02") +
              "\n" + usage_line("e2", 1795136402000, 30, 40, "0.02") + "\n");
    // A deleted session's copy is still read; a file that is not a transcript is not.
    write(sessions / "ses_b.jsonl.deleted.1795136500000",
          usage_line("e9", 1795136403000, 5, 5, "0.001", "claude-sonnet-4-5") + "\n");
    write(sessions / "notes.txt", usage_line("x", 1795136403000, 1, 1, "0"));
    // The workspace and config are never read.
    write(root / "workspace" / "data.jsonl", usage_line("w", 1795136403000, 7, 7, "0"));
    write(root / "openclaw.json", "{}");
    // The migrated database holds ses_a's first step, with a corrected cost, and a live step of its own.
    const auto db_path = root / "agents" / "main" / "agent" / "openclaw-agent.sqlite";
    std::filesystem::create_directories(db_path.parent_path());
    {
        sqlite3* db = nullptr;
        sqlite3_open_v2(burndot::path_to_utf8(db_path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                        nullptr);
        CHECK_EQ(sqlite3_exec(db,
                              "PRAGMA journal_mode=WAL;"
                              "CREATE TABLE transcript_events (session_id TEXT, seq INTEGER, event_json TEXT, "
                              "created_at INTEGER);",
                              nullptr, nullptr, nullptr),
                 SQLITE_OK);
        const std::string rows = std::string("INSERT INTO transcript_events VALUES ") + "('ses_a', 1, '" + kModel +
                                 "', 1795136400000), ('ses_a', 2, '" +
                                 usage_line("e1", 1795136401000, 10, 20, "0.015") +
                                 "', 1795136401000), ('ses_a', 3, '" + usage_line("e7", 1795136407000, 1, 2, "0.003") +
                                 "', 1795136407000), ('ses_a', 4, 'not json', 0)";
        CHECK_EQ(sqlite3_exec(db, rows.c_str(), nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(db);
    }
    const auto before = snapshot(db_path.parent_path());
    std::vector<burndot::Warning> warnings;
    const auto found = burndot::discover_logs(openclaw_only(home));
    CHECK_EQ(found.files.size(), 3u);
    auto rows = read_all(found, warnings);
    CHECK(snapshot(db_path.parent_path()) == before);
    CHECK_EQ(warnings.size(), 1u);
    rows = burndot::dedup_openclaw(std::move(rows));
    // e1 (database copy), e2 once, e7, and the deleted session's e9.
    CHECK_EQ(rows.size(), 4u);
    int database_e1 = 0;
    for (const auto& row : rows) {
        CHECK(row.source == burndot::Source::OpenClaw);
        if (row.input_tokens == 10) {
            ++database_e1;
            CHECK(row.stored_cost_usd.has_value() && *row.stored_cost_usd == 0.015);
            CHECK_EQ(row.model, "gpt-5");
            CHECK_EQ(row.route_provider, "openai");
            CHECK_EQ(row.session_id, "ses_a");
            CHECK_EQ(row.cache_read_tokens, 100);
            CHECK_EQ(row.timestamp_ms, 1795136401000LL);
        }
        if (row.input_tokens == 5) {
            CHECK_EQ(row.session_id, "ses_b");
            CHECK_EQ(row.model, "claude-sonnet-4-5");
        }
        if (row.input_tokens == 1) CHECK_EQ(row.model, "gpt-5");
    }
    CHECK_EQ(database_e1, 1);
    std::filesystem::remove_all(home);
}

TEST(openclaw_reads_older_names_and_counts_totals_beyond_the_parts) {
    const auto home = scratch("openclaw-old");
    // Clawdbot kept sessions directly under its root; the total holds 50 more than the parts.
    write(home / ".clawdbot" / "sessions" / "s1.jsonl",
          "{\"type\":\"message\",\"timestamp\":\"2026-11-20T01:00:00Z\",\"message\":{\"role\":\"assistant\","
          "\"model\":\"gpt-5\",\"usage\":{\"input\":10,\"output\":20,\"totalTokens\":80}}}\n"
          "{\"type\":\"message\",\"message\":{\"role\":\"assistant\",\"usage\":{\"input\":1.5,\"output\":2}}}\n");
    std::vector<burndot::Warning> warnings;
    auto rows = read_all(burndot::discover_logs(openclaw_only(home)), warnings);
    CHECK_EQ(rows.size(), 1u);
    CHECK_EQ(warnings.size(), 1u);
    if (!rows.empty()) {
        CHECK_EQ(rows[0].unexplained_tokens, 50);
        CHECK_EQ(rows[0].timestamp_ms, 1795136400000LL);
        CHECK(!rows[0].stored_cost_usd.has_value());
    }
    std::filesystem::remove_all(home);
}
