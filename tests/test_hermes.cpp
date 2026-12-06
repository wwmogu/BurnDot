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

// Hermes itself, played by a writable connection: the sessions table (with columns BurnDot never reads)
// and a messages table holding conversation text.
struct Hermes {
    sqlite3* db = nullptr;
    Hermes(const std::filesystem::path& path, bool with_costs) {
        sqlite3_open_v2(burndot::path_to_utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
        run("PRAGMA journal_mode=WAL");
        run(with_costs ? "CREATE TABLE sessions (id TEXT PRIMARY KEY, source TEXT, title TEXT, model TEXT, "
                         "billing_provider TEXT, started_at REAL NOT NULL, message_count INTEGER, "
                         "input_tokens INTEGER DEFAULT 0, output_tokens INTEGER DEFAULT 0, "
                         "cache_read_tokens INTEGER DEFAULT 0, cache_write_tokens INTEGER DEFAULT 0, "
                         "reasoning_tokens INTEGER DEFAULT 0, estimated_cost_usd REAL, actual_cost_usd REAL)"
                       : "CREATE TABLE sessions (id TEXT PRIMARY KEY, source TEXT, title TEXT, model TEXT, "
                         "started_at REAL NOT NULL, input_tokens INTEGER DEFAULT 0, output_tokens INTEGER DEFAULT 0)");
        run("CREATE TABLE messages (id INTEGER PRIMARY KEY, session_id TEXT, content TEXT)");
        run("INSERT INTO messages (session_id, content) VALUES ('s1', 'secret prompt')");
    }
    ~Hermes() { close(); }
    void run(const char* sql) { CHECK_EQ(sqlite3_exec(db, sql, nullptr, nullptr, nullptr), SQLITE_OK); }
    void close() {
        sqlite3_close(db);
        db = nullptr;
    }
};

const char* kRows =
    "INSERT INTO sessions VALUES "
    // A priced session with the provider's actual charge, and one with only Hermes's estimate.
    "('s1','cli','title one','anthropic/claude-sonnet-4-5','anthropic',1764666000.25,4,1200,300,50,20,40,0.30,0.34),"
    "('s2','cli','title two','gpt-5','openai',1764669600,2,500,100,0,0,0,0.01,NULL),"
    // Started but never billed: skipped.
    "('s3','cli','empty','gpt-5','openai',1764670000,0,0,0,0,0,0,NULL,NULL),"
    // No model: kept and flagged, never free.
    "('s4','cli','no model',NULL,NULL,1764670500,1,10,5,0,0,0,NULL,NULL)";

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

burndot::DiscoverOptions hermes_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Hermes);
    return options;
}

}  // namespace

TEST(hermes_reads_session_totals_and_logged_costs_from_state_db) {
    const auto home = scratch("hermes");
    const auto hermes = home / ".hermes";
    std::filesystem::create_directories(hermes / "sessions");
    {
        Hermes writer(hermes / "state.db", true);
        writer.run(kRows);
    }
    // Other files in the Hermes home are never listed.
    std::ofstream(hermes / "config.yaml") << "model: x\n";
    std::ofstream(hermes / ".env") << "KEY=synthetic\n";
    std::ofstream(hermes / "sessions" / "s1.json") << "{}";
    const auto before = snapshot(hermes);

    const auto found = burndot::discover_logs(hermes_only(home));
    CHECK_EQ(found.files.size(), 1u);
    CHECK(found.files[0].path.filename() == "state.db");
    std::vector<burndot::Warning> warnings;
    auto rows = read_all(found, &warnings);
    CHECK(warnings.empty());
    CHECK_EQ(rows.size(), 3u);
    const auto& first = rows[0];
    CHECK(first.source == burndot::Source::Hermes);
    CHECK_EQ(first.session_id, "s1");
    CHECK_EQ(first.model, "anthropic/claude-sonnet-4-5");
    CHECK_EQ(first.input_tokens, 1200);
    CHECK_EQ(first.output_tokens, 300);
    CHECK_EQ(first.cache_read_tokens, 50);
    CHECK_EQ(first.cache_creation_tokens, 20);
    CHECK_EQ(first.reasoning_tokens, 40);
    CHECK_EQ(first.timestamp_ms, 1764666000250);
    CHECK(first.stored_cost_usd.has_value());
    CHECK_NEAR(*first.stored_cost_usd, 0.34, 1e-12);  // the actual charge wins over the estimate
    CHECK_NEAR(*rows[1].stored_cost_usd, 0.01, 1e-12);
    CHECK_EQ(rows[2].model, "unknown");
    CHECK(!rows[2].stored_cost_usd.has_value());
    // Reading created and changed nothing.
    CHECK(snapshot(hermes) == before);
    std::filesystem::remove_all(home);
}

TEST(hermes_sees_rows_still_in_the_wal_and_an_older_schema) {
    const auto home = scratch("hermes-wal");
    const auto hermes = home / ".hermes";
    std::filesystem::create_directories(hermes);
    Hermes writer(hermes / "state.db", false);
    writer.run("PRAGMA wal_autocheckpoint=0");
    writer.run("INSERT INTO sessions VALUES ('o1','cli','t','gpt-5',1764666000,700,70)");
    CHECK(std::filesystem::exists(hermes / "state.db-wal"));

    const auto found = burndot::discover_logs(hermes_only(home));
    CHECK_EQ(found.files.size(), 1u);
    // The size covers the -wal, so a change there rescans the database.
    CHECK(found.files[0].size > std::filesystem::file_size(hermes / "state.db"));
    std::vector<burndot::Warning> warnings;
    auto rows = read_all(found, &warnings);
    CHECK(warnings.empty());
    CHECK_EQ(rows.size(), 1u);
    CHECK_EQ(rows[0].input_tokens, 700);
    CHECK_EQ(rows[0].cache_read_tokens, 0);  // the older table has no cache or cost columns
    CHECK(!rows[0].stored_cost_usd.has_value());
    writer.close();
    std::filesystem::remove_all(home);
}

TEST(hermes_reports_a_database_it_cannot_read) {
    const auto home = scratch("hermes-bad");
    std::filesystem::create_directories(home / "h1");
    std::ofstream(home / "h1" / "state.db") << "not a database";
    std::filesystem::create_directories(home / "h2");
    {
        sqlite3* db = nullptr;
        sqlite3_open(burndot::path_to_utf8(home / "h2" / "state.db").c_str(), &db);
        sqlite3_exec(db, "CREATE TABLE other(a)", nullptr, nullptr, nullptr);
        sqlite3_close(db);
    }
    auto options = hermes_only(home);
    options.env_of(burndot::Source::Hermes, 0) = burndot::path_to_utf8(home / "h1") + "," +
                                                 burndot::path_to_utf8(home / "h2") + "," +
                                                 burndot::path_to_utf8(home / "missing");
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 2u);
    CHECK_EQ(found.searched.size(), 3u);
    for (const auto& file : found.files) {
        const auto parsed = burndot::parse_log_file(file);
        CHECK(parsed.unread);
        CHECK(parsed.records.empty());
        CHECK_EQ(parsed.warnings.size(), 1u);
        CHECK(parsed.warnings[0].kind == burndot::WarningKind::Skipped);
    }
    std::filesystem::remove_all(home);
}

TEST(hermes_dedups_a_database_reached_twice_and_rejects_bad_counts) {
    using V = burndot::SqliteValue;
    auto text = [](const char* s) { return V::of(std::string(s)); };
    auto row = [&](const char* id, V input) {
        return std::vector<V>{text(id), text("gpt-5"),
                              V{},      V{V::Type::Real, 0, 1764666000.0, {}},
                              input,    V::of(std::int64_t{10}),
                              V{},      V{},
                              V{},      V{},
                              V{}};
    };
    const std::vector<std::vector<V>> rows = {row("a", V::of(std::int64_t{100})), row("b", text("12")),
                                              row("c", V{V::Type::Real, 0, 2.5, {}}), row("", V::of(std::int64_t{5}))};
    const auto parsed = burndot::parse_hermes_sessions(rows, "state.db", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.warnings.size(), 3u);  // text count, fractional count, no id
    auto twice = parsed.records;
    twice.push_back(parsed.records[0]);
    twice.back().output_tokens = 20;
    const auto kept = burndot::dedup_hermes(twice);
    CHECK_EQ(kept.size(), 1u);
    CHECK_EQ(kept[0].output_tokens, 20);
}
