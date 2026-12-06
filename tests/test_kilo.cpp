#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/source.hpp"

#include "sqlite3.h"

#include <filesystem>
#include <string>

namespace {

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

// Kilo CLI, played by a writable connection: OpenCode's older tables.
void make_kilo(const std::filesystem::path& path, const char* rows) {
    std::filesystem::create_directories(path.parent_path());
    sqlite3* db = nullptr;
    sqlite3_open_v2(burndot::path_to_utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    CHECK_EQ(sqlite3_exec(db,
                          "CREATE TABLE session (id TEXT PRIMARY KEY, project_id TEXT, parent_id TEXT, directory TEXT, "
                          "title TEXT, time_created INTEGER, time_updated INTEGER);"
                          "CREATE TABLE message (id TEXT PRIMARY KEY, session_id TEXT, time_created INTEGER, "
                          "time_updated INTEGER, data TEXT);"
                          "INSERT INTO session VALUES ('ses_1','prj','', '/home/alice/acme','secret title',0,0);",
                          nullptr, nullptr, nullptr),
             SQLITE_OK);
    CHECK_EQ(sqlite3_exec(db, rows, nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(db);
}

burndot::DiscoverOptions kilo_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Kilo);
    return options;
}

}  // namespace

TEST(kilo_reads_assistant_usage_from_kilo_db_and_its_channel_databases) {
    const auto home = scratch("kilo-home");
    const auto data = home / ".local" / "share" / "kilo";
    make_kilo(data / "kilo.db",
              "INSERT INTO message VALUES "
              "('msg_1','ses_1',1795136401000,0,'{\"role\":\"assistant\",\"modelID\":\"anthropic/claude-sonnet-4.5\","
              "\"providerID\":\"kilo\",\"cost\":0.02,\"tokens\":{\"input\":10,\"output\":20,\"reasoning\":5,"
              "\"cache\":{\"read\":300,\"write\":40}}}'),"
              "('msg_2','ses_1',1795136400500,0,'{\"role\":\"user\",\"text\":\"secret prompt\"}')");
    // A channel database from before the rename, holding the same message: counted once.
    make_kilo(data / "opencode-beta.db",
              "INSERT INTO message VALUES "
              "('msg_1','ses_1',1795136401000,0,'{\"role\":\"assistant\",\"modelID\":\"anthropic/claude-sonnet-4.5\","
              "\"providerID\":\"kilo\",\"cost\":0.02,\"tokens\":{\"input\":10,\"output\":20,\"reasoning\":5,"
              "\"cache\":{\"read\":300,\"write\":40}}}')");
    // OpenCode's own database name is not Kilo's.
    make_kilo(data / "opencode.db", "SELECT 1");

    const auto found = burndot::discover_logs(kilo_only(home));
    CHECK_EQ(found.files.size(), 2u);
    std::vector<burndot::UsageRecord> rows;
    std::vector<burndot::Warning> warnings;
    for (const auto& file : found.files) {
        auto parsed = burndot::parse_log_file(file);
        warnings.insert(warnings.end(), parsed.warnings.begin(), parsed.warnings.end());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    CHECK(warnings.empty());
    rows = burndot::dedup_kilo(std::move(rows));
    CHECK_EQ(rows.size(), 1u);
    if (!rows.empty()) {
        const auto& row = rows[0];
        CHECK(row.source == burndot::Source::Kilo);
        CHECK_EQ(row.dedup_key, "kilo:msg_1");
        CHECK_EQ(row.model, "anthropic/claude-sonnet-4.5");
        CHECK_EQ(row.route_provider, "kilo");
        CHECK_EQ(row.project, "acme");
        CHECK_EQ(row.input_tokens, 10);
        CHECK_EQ(row.output_tokens, 25);
        CHECK_EQ(row.reasoning_tokens, 5);
        CHECK_EQ(row.cache_read_tokens, 300);
        CHECK(row.stored_cost_usd.has_value() && *row.stored_cost_usd == 0.02);
    }

    // KILO_DATA_DIR names the data folder itself.
    auto options = kilo_only(home);
    options.env_of(burndot::Source::Kilo, 0) = burndot::path_to_utf8(home / "elsewhere");
    make_kilo(home / "elsewhere" / "kilo-dev.db", "SELECT 1");
    CHECK_EQ(burndot::discover_logs(options).files.size(), 1u);
    std::filesystem::remove_all(home);
}
