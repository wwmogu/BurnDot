#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/source.hpp"

#include "sqlite3.h"
#include "zstd.h"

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

std::string zstd(const std::string& body) {
    std::string compressed(ZSTD_compressBound(body.size()), '\0');
    const std::size_t size = ZSTD_compress(compressed.data(), compressed.size(), body.data(), body.size(), 3);
    CHECK(!ZSTD_isError(size));
    compressed.resize(size);
    return compressed;
}

struct Thread {
    const char* id;
    const char* updated_at;
    const char* data_type;
    std::string data;
    const char* folders;  // nullptr: NULL
};

// Zed's threads.db, played by a writable connection. newer adds the columns later versions have.
void make_zed(const std::filesystem::path& path, const std::vector<Thread>& threads, bool newer = true) {
    std::filesystem::create_directories(path.parent_path());
    sqlite3* db = nullptr;
    sqlite3_open_v2(burndot::path_to_utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    CHECK_EQ(sqlite3_exec(db,
                          newer ? "PRAGMA journal_mode=WAL;"
                                  "CREATE TABLE threads (id TEXT PRIMARY KEY, summary TEXT NOT NULL, updated_at TEXT "
                                  "NOT NULL, data_type TEXT NOT NULL, data BLOB NOT NULL, parent_id TEXT, folder_paths "
                                  "TEXT, folder_paths_order TEXT, created_at TEXT);"
                                : "CREATE TABLE threads (id TEXT PRIMARY KEY, summary TEXT NOT NULL, updated_at TEXT "
                                  "NOT NULL, data_type TEXT NOT NULL, data BLOB NOT NULL);",
                          nullptr, nullptr, nullptr),
             SQLITE_OK);
    sqlite3_stmt* insert = nullptr;
    sqlite3_prepare_v2(db,
                       newer ? "INSERT INTO threads (id, summary, updated_at, data_type, data, folder_paths) VALUES "
                               "(?, 'secret summary', ?, ?, ?, ?)"
                             : "INSERT INTO threads VALUES (?, 'secret summary', ?, ?, ?)",
                       -1, &insert, nullptr);
    for (const auto& thread : threads) {
        sqlite3_bind_text(insert, 1, thread.id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(insert, 2, thread.updated_at, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(insert, 3, thread.data_type, -1, SQLITE_TRANSIENT);
        sqlite3_bind_blob(insert, 4, thread.data.data(), static_cast<int>(thread.data.size()), SQLITE_TRANSIENT);
        if (newer) {
            if (thread.folders)
                sqlite3_bind_text(insert, 5, thread.folders, -1, SQLITE_TRANSIENT);
            else
                sqlite3_bind_null(insert, 5);
        }
        CHECK_EQ(sqlite3_step(insert), SQLITE_DONE);
        sqlite3_reset(insert);
    }
    sqlite3_finalize(insert);
    sqlite3_close(db);
}

// A thread as Zed serializes it: messages (never read), the running totals with zero counts left out, the model.
std::string thread_json(const char* usage, const char* model) {
    return std::string(R"({"version":"0.3.0","title":"secret title","messages":[{"User":{"content":[{"Text":)"
                       R"("secret prompt"}]}}],"updated_at":"2026-11-30T09:00:00Z","cumulative_token_usage":)") +
           usage + (model ? std::string(R"(,"model":)") + model : std::string()) + "}";
}

burndot::DiscoverOptions zed_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Zed);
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

TEST(zed_reads_each_threads_totals_and_never_writes_beside_the_database) {
    const auto home = scratch("zed-home");
    const auto folder = home / ".local" / "share" / "zed" / "threads";
    make_zed(folder / "threads.db",
             {
                 {"t1", "2026-12-01T10:00:00.123456+00:00", "zstd",
                  zstd(thread_json(R"({"input_tokens":1200,"output_tokens":300,"cache_creation_input_tokens":200,)"
                                   R"("cache_read_input_tokens":4000})",
                                   R"({"provider":"anthropic","model":"claude-sonnet-4-5"})")),
                  "/home/alice/acme\n/home/alice/other"},
                 // Plain JSON, no model, no folders.
                 {"t2", "2026-12-01T11:00:00Z", "json", thread_json(R"({"output_tokens":7})", nullptr), nullptr},
                 // No usage yet: nothing.
                 {"t3", "2026-12-01T12:00:00Z", "zstd", zstd(thread_json("{}", nullptr)), nullptr},
                 // Unknown data type, broken zstd, a fractional count: reported.
                 {"t4", "2026-12-01T12:00:00Z", "bson", "x", nullptr},
                 {"t5", "2026-12-01T12:00:00Z", "zstd", "not zstd", nullptr},
                 {"t6", "2026-12-01T12:00:00Z", "json", thread_json(R"({"input_tokens":1.5})", nullptr), nullptr},
             });
    make_zed(home / ".local" / "share" / "zed" / "db" / "other.db", {});
    const auto before = snapshot(folder);
    std::vector<burndot::Warning> warnings;
    const auto found = burndot::discover_logs(zed_only(home));
    CHECK_EQ(found.files.size(), 1u);
    auto rows = read_all(found, warnings);
    CHECK(snapshot(folder) == before);
    CHECK_EQ(rows.size(), 2u);
    CHECK_EQ(warnings.size(), 2u);
    if (rows.size() == 2) {
        const auto& first = rows[0];
        CHECK(first.source == burndot::Source::Zed);
        CHECK_EQ(first.dedup_key, "zed:t1");
        CHECK_EQ(first.session_id, "t1");
        CHECK_EQ(first.project, "acme");
        CHECK_EQ(first.model, "claude-sonnet-4-5");
        CHECK_EQ(first.route_provider, "anthropic");
        CHECK_EQ(first.timestamp_ms, 1796119200123LL);
        CHECK_EQ(first.input_tokens, 1200);
        CHECK_EQ(first.output_tokens, 300);
        CHECK_EQ(first.cache_creation_tokens, 200);
        CHECK_EQ(first.cache_read_tokens, 4000);
        CHECK(!first.stored_cost_usd.has_value());
        CHECK_EQ(rows[1].model, "unknown");
        CHECK_EQ(rows[1].output_tokens, 7);
        CHECK(rows[1].project.empty());
    }
    std::filesystem::remove_all(home);
}

TEST(zed_reads_an_older_table_reports_an_unknown_schema_and_counts_a_root_once) {
    const auto home = scratch("zed-roots");
    const auto root = home / "zd";
    make_zed(root / "threads" / "threads.db",
             {{"t1", "2026-12-01T10:00:00Z", "zstd", zstd(thread_json(R"({"input_tokens":10})", nullptr)), nullptr}},
             false);
    auto options = zed_only(home);
    options.env_of(burndot::Source::Zed, 0) = burndot::path_to_utf8(root) + "," + burndot::path_to_utf8(root);
    std::vector<burndot::Warning> warnings;
    auto rows = burndot::dedup_zed(read_all(burndot::discover_logs(options), warnings));
    CHECK_EQ(rows.size(), 1u);
    CHECK(warnings.empty());

    // XDG_DATA_HOME is used when ZED_DATA_DIR is unset; the local app data folder (Windows) is searched too.
    options.env_of(burndot::Source::Zed, 0).clear();
    options.env_of(burndot::Source::Zed, 1) = burndot::path_to_utf8(home / "xdg");
    options.local_app_data = home / "local";
    make_zed(home / "xdg" / "zed" / "threads" / "threads.db",
             {{"t2", "2026-12-01T10:00:00Z", "json", thread_json(R"({"input_tokens":5})", nullptr), nullptr}});
    make_zed(home / "local" / "Zed" / "threads" / "threads.db",
             {{"t3", "2026-12-01T10:00:00Z", "json", thread_json(R"({"input_tokens":6})", nullptr), nullptr}});
    const auto both = burndot::discover_logs(options);
    CHECK_EQ(both.files.size(), 2u);
    CHECK_EQ(both.searched.size(), 2u);

    const auto other = home / "other";
    std::filesystem::create_directories(other / "threads");
    sqlite3* db = nullptr;
    sqlite3_open_v2(burndot::path_to_utf8(other / "threads" / "threads.db").c_str(), &db,
                    SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    sqlite3_exec(db, "CREATE TABLE threads (id TEXT, summary TEXT)", nullptr, nullptr, nullptr);
    sqlite3_close(db);
    options.env_of(burndot::Source::Zed, 0) = burndot::path_to_utf8(other);
    warnings.clear();
    rows = read_all(burndot::discover_logs(options), warnings);
    CHECK(rows.empty());
    CHECK_EQ(warnings.size(), 1u);
    std::filesystem::remove_all(home);
}
