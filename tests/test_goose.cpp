#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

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

// Goose itself, played by a writable connection: the sessions table (with columns BurnDot never reads) and
// a messages table holding conversation text.
struct Goose {
    sqlite3* db = nullptr;
    Goose(const std::filesystem::path& path, bool accumulated) {
        std::filesystem::create_directories(path.parent_path());
        sqlite3_open_v2(burndot::path_to_utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
        run("PRAGMA journal_mode=WAL");
        run(accumulated ? "CREATE TABLE sessions (id TEXT PRIMARY KEY, name TEXT, description TEXT, working_dir TEXT, "
                          "created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP, total_tokens INTEGER, input_tokens INTEGER, "
                          "output_tokens INTEGER, accumulated_total_tokens INTEGER, accumulated_input_tokens INTEGER, "
                          "accumulated_output_tokens INTEGER, provider_name TEXT, model_config_json TEXT, "
                          "cache_read_tokens INTEGER, cache_write_tokens INTEGER, "
                          "accumulated_cache_read_tokens INTEGER, accumulated_cache_write_tokens INTEGER)"
                        : "CREATE TABLE sessions (id TEXT PRIMARY KEY, description TEXT, working_dir TEXT, "
                          "created_at TIMESTAMP, total_tokens INTEGER, input_tokens INTEGER, output_tokens INTEGER, "
                          "model_config_json TEXT)");
        run("CREATE TABLE messages (id INTEGER PRIMARY KEY, session_id TEXT, content_json TEXT)");
        run("INSERT INTO messages (session_id, content_json) VALUES ('20261120_1', 'secret prompt')");
    }
    ~Goose() { close(); }
    void run(const char* sql) { CHECK_EQ(sqlite3_exec(db, sql, nullptr, nullptr, nullptr), SQLITE_OK); }
    void close() {
        sqlite3_close(db);
        db = nullptr;
    }
};

const char* kRows =
    "INSERT INTO sessions VALUES "
    // The accumulated counts cover compactions; the plain ones only the current context. Input includes the
    // accumulated cache (800 read, 100 written).
    "('20261120_1','name','desc','/home/alice/acme','2026-11-20 01:00:00',500,400,100,1500,1200,250,"
    "'anthropic','{\"model_name\":\"claude-sonnet-4-5\",\"context_limit\":200000}',300,0,800,100),"
    // No accumulated counts yet: the plain ones, with the plain cache.
    "('20261120_2','name','desc','/home/alice/acme/','2026-11-20T02:00:00Z',60,50,10,NULL,NULL,NULL,"
    "'openai','{\"model_name\":\"gpt-5\"}',20,NULL,NULL,NULL),"
    // Started but never used: skipped. No model config: flagged.
    "('20261120_3','name','desc','/home/alice','2026-11-20 03:00:00',0,0,0,0,0,0,'openai','{}',0,0,0,0),"
    "('20261120_4','name','desc','/home/alice','2026-11-20 04:00:00',10,5,5,NULL,NULL,NULL,NULL,NULL,"
    "NULL,NULL,NULL,NULL),"
    // More cache than input: counted as reported, with one note for the database.
    "('20261120_5','name','desc','/home/alice','2026-11-20 05:00:00',12,10,2,NULL,NULL,NULL,'openai',"
    "'{\"model_name\":\"gpt-5\"}',30,0,NULL,NULL)";

std::vector<burndot::UsageRecord> read_all(const burndot::DiscoverResult& found,
                                           std::vector<burndot::Warning>* warnings = nullptr) {
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        auto parsed = burndot::parse_log_file(file);
        if (warnings) warnings->insert(warnings->end(), parsed.warnings.begin(), parsed.warnings.end());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    return rows;
}

burndot::DiscoverOptions goose_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Goose);
    return options;
}

std::int64_t stamp(const char* text) {
    std::int64_t ms = 0;
    CHECK(burndot::parse_timestamp_ms(text, ms));
    return ms;
}

}  // namespace

TEST(goose_reads_session_totals_and_never_writes_beside_the_database) {
    const auto home = scratch("goose-home");
    const auto sessions = home / ".local" / "share" / "goose" / "sessions";
    {
        Goose goose(sessions / "sessions.db", true);
        goose.run(kRows);
    }
    const auto before = snapshot(sessions);
    std::vector<burndot::Warning> warnings;
    auto rows = read_all(burndot::discover_logs(goose_only(home)), &warnings);
    CHECK_EQ(warnings.size(), 1u);
    CHECK(warnings[0].kind == burndot::WarningKind::Info);
    CHECK(snapshot(sessions) == before);
    CHECK_EQ(rows.size(), 4u);
    const auto& first = rows[0];
    CHECK(first.source == burndot::Source::Goose);
    CHECK_EQ(first.session_id, "20261120_1");
    CHECK_EQ(first.model, "claude-sonnet-4-5");
    CHECK_EQ(first.project, "acme");
    CHECK_EQ(first.timestamp_ms, stamp("2026-11-20T01:00:00Z"));
    CHECK_EQ(first.input_tokens, 300);
    CHECK_EQ(first.cache_read_tokens, 800);
    CHECK_EQ(first.cache_creation_tokens, 100);
    CHECK_EQ(first.output_tokens, 250);
    CHECK_EQ(first.unexplained_tokens, 50);
    CHECK_EQ(rows[1].input_tokens, 30);
    CHECK_EQ(rows[1].cache_read_tokens, 20);
    CHECK_EQ(rows[1].output_tokens, 10);
    CHECK_EQ(rows[1].project, "acme");
    CHECK_EQ(rows[1].timestamp_ms, stamp("2026-11-20T02:00:00Z"));
    CHECK_EQ(rows[2].model, "unknown");
    CHECK_EQ(rows[2].cache_read_tokens, 0);
    CHECK_EQ(rows[3].input_tokens, 10);
    CHECK_EQ(rows[3].cache_read_tokens, 30);
    CHECK_EQ(rows[3].unexplained_tokens, 0);
    std::filesystem::remove_all(home);
}

TEST(goose_finds_its_windows_data_folder_under_the_roaming_folder) {
    const auto home = scratch("goose-roaming");
    const auto roaming = home / "Roaming";
    {
        Goose goose(roaming / "Block" / "goose" / "data" / "sessions" / "sessions.db", false);
        goose.run(
            "INSERT INTO sessions VALUES ('w','d','/home/alice/acme','2026-11-20 05:00:00',30,20,10,"
            "'{\"model_name\":\"gpt-5\"}')");
    }
    auto options = goose_only(home);
    options.roaming = roaming;
    auto rows = read_all(burndot::discover_logs(options));
    CHECK_EQ(rows.size(), 1u);
    if (!rows.empty()) CHECK_EQ(rows[0].session_id, "w");
    // Without a roaming folder nothing is found there.
    options.roaming.clear();
    CHECK(read_all(burndot::discover_logs(options)).empty());
    std::filesystem::remove_all(home);
}

TEST(goose_reads_an_older_schema_and_counts_a_database_once) {
    const auto home = scratch("goose-old");
    const auto root = home / "goose-root";
    {
        Goose goose(root / "data" / "sessions" / "sessions.db", false);
        goose.run(
            "INSERT INTO sessions VALUES ('a','d','/home/alice/acme','2026-11-20 05:00:00',30,20,10,"
            "'{\"model_name\":\"gpt-5\"}')");
    }
    // GOOSE_PATH_ROOT moves Goose's data under <root>/data; the same root twice counts once.
    auto options = goose_only(home);
    options.env_of(burndot::Source::Goose, 0) = burndot::path_to_utf8(root) + "," + burndot::path_to_utf8(root);
    auto rows = read_all(burndot::discover_logs(options));
    CHECK_EQ(rows.size(), 2u);
    rows = burndot::dedup_goose(std::move(rows));
    CHECK_EQ(rows.size(), 1u);
    CHECK_EQ(rows[0].input_tokens, 20);
    CHECK_EQ(rows[0].model, "gpt-5");

    // A database without a sessions table, or with a fractional count, is reported, not guessed.
    const auto bad = home / "bad" / "data" / "sessions";
    {
        Goose goose(bad / "sessions.db", false);
        goose.run("INSERT INTO sessions VALUES ('b','d','/home/alice','2026-11-20 05:00:00',3,1.5,1,NULL)");
    }
    options.env_of(burndot::Source::Goose, 0) = burndot::path_to_utf8(home / "bad");
    std::vector<burndot::Warning> warnings;
    rows = read_all(burndot::discover_logs(options), &warnings);
    CHECK(rows.empty());
    CHECK_EQ(warnings.size(), 1u);
    std::filesystem::remove_all(home);
}
