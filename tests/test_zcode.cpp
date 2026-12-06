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

// ZCode, played by a writable connection.
void make_zcode(const std::filesystem::path& path, const char* sql) {
    std::filesystem::create_directories(path.parent_path());
    sqlite3* db = nullptr;
    sqlite3_open_v2(burndot::path_to_utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    CHECK_EQ(sqlite3_exec(db, sql, nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(db);
}

const char* kSchema =
    "PRAGMA journal_mode=WAL;"
    "CREATE TABLE session (id TEXT PRIMARY KEY, directory TEXT, title TEXT, version TEXT);"
    "CREATE TABLE model_usage (id TEXT PRIMARY KEY, session_id TEXT, started_at INTEGER, model_id TEXT, "
    "provider_id TEXT, status TEXT, input_tokens INTEGER, output_tokens INTEGER, cache_creation_input_tokens "
    "INTEGER, cache_read_input_tokens INTEGER, computed_total_tokens INTEGER, prompt TEXT, raw_usage TEXT);"
    "INSERT INTO session VALUES ('ses_1', '/home/alice/acme', 'secret title', '1.0');";

burndot::DiscoverOptions zcode_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::ZCode);
    return options;
}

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

}  // namespace

TEST(zcode_reads_completed_usage_rows_and_never_writes_beside_the_database) {
    const auto home = scratch("zcode-home");
    const auto folder = home / ".zcode" / "cli" / "db";
    std::string sql = kSchema;
    sql +=
        "INSERT INTO model_usage VALUES "
        // Input 1000 holds 600 cache reads and 300 cache writes; the total has 50 more.
        "('u1','ses_1',1795136401000,'glm-4.6','zai','completed',1000,80,300,600,1130,'secret prompt','{}'),"
        "('u2','ses_1',1795136402000,'glm-4.6','zai','failed',500,0,0,0,500,'secret prompt','{}'),"
        "('u3','ses_1',1795136403000,'glm-4.6','zai','running',500,0,0,0,500,NULL,NULL),"
        // More cache than input: bounded by input.
        "('u4','ses_1',1795136404000,'glm-4.6',NULL,'completed',100,10,50,200,NULL,NULL,NULL),"
        // No start time: dated by the database file. No model: "unknown".
        "('u5','ses_1',NULL,'glm-4.6',NULL,'completed',5,5,0,0,NULL,NULL,NULL),"
        "('u7','ses_1',1795136407000,'',NULL,'completed',3,3,0,0,NULL,NULL,NULL),"
        // No session: reported.
        "('u8',NULL,1795136408000,'glm-4.6',NULL,'completed',4,4,0,0,NULL,NULL,NULL),"
        // A fractional count: reported.
        "('u6','ses_1',1795136406000,'glm-4.6',NULL,'completed',1.5,5,0,0,NULL,NULL,NULL);";
    make_zcode(folder / "db.sqlite", sql.c_str());
    const auto before = snapshot(folder);
    std::vector<burndot::Warning> warnings;
    auto rows = read_all(burndot::discover_logs(zcode_only(home)), warnings);
    CHECK(snapshot(folder) == before);
    CHECK_EQ(rows.size(), 4u);
    CHECK_EQ(warnings.size(), 2u);
    if (rows.size() == 4) {
        const auto& first = rows[0];
        CHECK(first.source == burndot::Source::ZCode);
        CHECK_EQ(first.dedup_key, "zcode:u1");
        CHECK_EQ(first.session_id, "ses_1");
        CHECK_EQ(first.project, "acme");
        CHECK_EQ(first.model, "glm-4.6");
        CHECK_EQ(first.route_provider, "zai");
        CHECK_EQ(first.timestamp_ms, 1795136401000LL);
        CHECK_EQ(first.input_tokens, 100);
        CHECK_EQ(first.cache_read_tokens, 600);
        CHECK_EQ(first.cache_creation_tokens, 300);
        CHECK_EQ(first.output_tokens, 80);
        CHECK_EQ(first.unexplained_tokens, 50);
        CHECK(!first.stored_cost_usd.has_value());
        CHECK_EQ(rows[1].cache_read_tokens, 100);
        CHECK_EQ(rows[1].cache_creation_tokens, 0);
        CHECK_EQ(rows[1].input_tokens, 0);
        CHECK_EQ(rows[2].dedup_key, "zcode:u5");
        CHECK_EQ(rows[2].timestamp_ms, burndot::discover_logs(zcode_only(home)).files[0].mtime_unix_ms);
        CHECK_EQ(rows[3].dedup_key, "zcode:u7");
        CHECK_EQ(rows[3].model, "unknown");
    }
    std::filesystem::remove_all(home);
}

TEST(zcode_reports_an_unknown_schema_and_counts_a_root_once) {
    const auto home = scratch("zcode-roots");
    const auto root = home / "zc";
    std::string sql = kSchema;
    sql +=
        "INSERT INTO model_usage VALUES "
        "('u1','ses_1',1795136401000,'glm-4.6','zai','completed',10,5,0,0,15,NULL,NULL);";
    make_zcode(root / "cli" / "db" / "db.sqlite", sql.c_str());
    auto options = zcode_only(home);
    options.env_of(burndot::Source::ZCode, 0) = burndot::path_to_utf8(root) + "," + burndot::path_to_utf8(root);
    std::vector<burndot::Warning> warnings;
    auto rows = burndot::dedup_zcode(read_all(burndot::discover_logs(options), warnings));
    CHECK_EQ(rows.size(), 1u);
    CHECK(warnings.empty());

    const auto other = home / "other";
    make_zcode(other / "cli" / "db" / "db.sqlite", "CREATE TABLE model_usage (id TEXT, session_id TEXT)");
    options.env_of(burndot::Source::ZCode, 0) = burndot::path_to_utf8(other);
    warnings.clear();
    rows = read_all(burndot::discover_logs(options), warnings);
    CHECK(rows.empty());
    CHECK_EQ(warnings.size(), 1u);
    std::filesystem::remove_all(home);
}
