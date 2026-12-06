#include "test_runner.hpp"

#include "burndot/paths.hpp"
#include "burndot/sqlite_read.hpp"

#include "sqlite3.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace {

using burndot::SqliteOpenMode;
using burndot::SqliteReader;
using burndot::SqliteValue;

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

// Every file in a folder with its bytes and modified time, to show that a read changed nothing, touched
// nothing and added nothing.
std::map<std::string, std::string> snapshot(const std::filesystem::path& dir) {
    std::map<std::string, std::string> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        std::ifstream input(entry.path(), std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        bytes += '@' + std::to_string(std::filesystem::last_write_time(entry.path()).time_since_epoch().count());
        files[burndot::path_to_utf8(entry.path().filename())] = std::move(bytes);
    }
    return files;
}

// The program that owns a database, played by a writable connection.
struct Writer {
    sqlite3* db = nullptr;
    Writer(const std::filesystem::path& path, bool wal) {
        sqlite3_open_v2(burndot::path_to_utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
        if (wal) run("PRAGMA journal_mode=WAL");
        run("CREATE TABLE usage(id TEXT PRIMARY KEY, model TEXT, input INTEGER, cost REAL, note BLOB)");
        run("INSERT INTO usage VALUES('m1','gpt-5',100,0.5,NULL)");
    }
    ~Writer() { close(); }
    void run(const char* sql) { CHECK_EQ(sqlite3_exec(db, sql, nullptr, nullptr, nullptr), SQLITE_OK); }
    void close() {
        sqlite3_close(db);
        db = nullptr;
    }
};

std::int64_t count_rows(SqliteReader& reader) {
    std::int64_t count = -1;
    std::string error;
    CHECK(reader.query(
        "SELECT count(*) FROM usage", {},
        [&](const std::vector<SqliteValue>& row) {
            count = row[0].integer;
            return true;
        },
        error));
    return count;
}

}  // namespace

TEST(sqlite_rollback_database_is_read_without_side_files) {
    const auto dir = scratch("sqlite-rollback");
    const auto db = dir / "usage.db";
    Writer(db, false).close();
    const auto before = snapshot(dir);

    std::string error;
    auto reader = SqliteReader::open(db, error);
    CHECK(reader.has_value());
    CHECK(reader->mode() == SqliteOpenMode::Shared);
    CHECK_EQ(count_rows(*reader), 1);
    CHECK(snapshot(dir) == before);
    reader.reset();
    CHECK(snapshot(dir) == before);
}

TEST(sqlite_closed_wal_database_is_read_as_a_snapshot_without_side_files) {
    // A normal read-only open of a WAL database whose program has closed it creates -wal and -shm and
    // leaves them behind. BurnDot must not.
    const auto dir = scratch("sqlite-wal-closed");
    const auto db = dir / "usage.db";
    Writer(db, true).close();
    const auto before = snapshot(dir);
    CHECK_EQ(before.size(), 1u);

    std::string error;
    auto reader = SqliteReader::open(db, error);
    CHECK(reader.has_value());
    CHECK(reader->mode() == SqliteOpenMode::Snapshot);
    CHECK_EQ(count_rows(*reader), 1);
    CHECK(snapshot(dir) == before);
    reader.reset();
    CHECK(snapshot(dir) == before);
}

TEST(sqlite_open_wal_database_shows_rows_still_in_the_wal) {
    const auto dir = scratch("sqlite-wal-open");
    const auto db = dir / "usage.db";
    Writer writer(db, true);
    writer.run("PRAGMA wal_autocheckpoint=0");
    writer.run("INSERT INTO usage VALUES('m2','gpt-5',200,1.0,NULL)");
    CHECK(std::filesystem::exists(dir / "usage.db-wal"));
    CHECK(std::filesystem::exists(dir / "usage.db-shm"));

    std::string error;
    auto reader = SqliteReader::open(db, error);
    CHECK(reader.has_value());
    CHECK(reader->mode() == SqliteOpenMode::Shared);
    CHECK_EQ(count_rows(*reader), 2);
    reader.reset();

    // The program can still write after BurnDot has read.
    writer.run("INSERT INTO usage VALUES('m3','gpt-5',300,1.5,NULL)");
    writer.close();
}

namespace {

// The folder of a program that stopped while its database was open: the main file, a -wal and a -shm,
// copied from a live writer. The -wal holds a row the main file lacks yet, or is empty after a
// checkpoint. Nothing holds a lock on the copies.
std::filesystem::path left_side_files(const char* name, bool empty_wal) {
    const auto live = scratch((std::string(name) + "-live").c_str());
    const auto dir = scratch(name);
    Writer writer(live / "usage.db", true);
    writer.run("PRAGMA wal_autocheckpoint=0");
    writer.run("INSERT INTO usage VALUES('m2','gpt-5',200,1.0,NULL)");
    if (empty_wal) writer.run("PRAGMA wal_checkpoint(TRUNCATE)");
    for (const char* file : {"usage.db", "usage.db-wal", "usage.db-shm"})
        std::filesystem::copy_file(live / file, dir / file);
    writer.close();
    CHECK_EQ(std::filesystem::file_size(dir / "usage.db-wal") == 0, empty_wal);
    return dir;
}

}  // namespace

TEST(sqlite_side_files_a_program_left_are_read_but_never_written) {
    // SQLite's first connection to a WAL database resets the -shm, and every reader writes its read mark
    // there. Both would change a file that belongs to the program, so the -shm is opened read-only.
    for (const bool empty_wal : {false, true}) {
        const auto dir = left_side_files(empty_wal ? "sqlite-left-empty" : "sqlite-left", empty_wal);
        const auto before = snapshot(dir);
        CHECK_EQ(before.size(), 3u);

        std::string error;
        auto reader = SqliteReader::open(dir / "usage.db", error);
        CHECK(reader.has_value());
        CHECK(reader->mode() == SqliteOpenMode::Shared);
        CHECK_EQ(count_rows(*reader), 2);
        CHECK(snapshot(dir) == before);
        reader.reset();
        CHECK(snapshot(dir) == before);
    }
}

namespace {

void refuses_every_write(bool wal) {
    const auto dir = scratch(wal ? "sqlite-no-write-wal" : "sqlite-no-write");
    const auto db = dir / "usage.db";
    Writer(db, wal).close();
    const auto before = snapshot(dir);

    std::string error;
    auto reader = SqliteReader::open(db, error);
    CHECK(reader.has_value());
    CHECK(reader->mode() == (wal ? SqliteOpenMode::Snapshot : SqliteOpenMode::Shared));
    const auto ignore = [](const std::vector<SqliteValue>&) { return true; };
    for (const char* sql : {"INSERT INTO usage VALUES('x','y',1,1,NULL)",
                            "DELETE FROM usage",
                            "CREATE TABLE other(a)",
                            "PRAGMA journal_mode=WAL",
                            "VACUUM",
                            "ATTACH DATABASE 'other.db' AS other",
                            "SELECT 1; DELETE FROM usage",
                            "PRAGMA query_only=0",
                            "PRAGMA writable_schema=1",
                            "BEGIN",
                            "SAVEPOINT s",
                            "REINDEX",
                            "PRAGMA optimize",
                            "PRAGMA temp_store_directory='.'",
                            " /* c */ -- d\n pragma query_only=0",
                            "VACUUM INTO 'copy.db'",
                            "BEGIN IMMEDIATE",
                            "ANALYZE",
                            "PRAGMA wal_checkpoint",
                            "WITH t AS (SELECT 1) DELETE FROM usage"}) {
        error.clear();
        CHECK(!reader->query(sql, {}, ignore, error));
        CHECK(!error.empty());
    }
    // Queries pass, also after comments and as WITH.
    error.clear();
    CHECK(reader->query(" -- note\n /* x */ with t(n) AS (SELECT count(*) FROM usage) SELECT n FROM t", {}, ignore,
                        error));
    CHECK(reader->query("select 1", {}, ignore, error));
    CHECK_EQ(count_rows(*reader), 1);
    reader.reset();
    CHECK(snapshot(dir) == before);
}

}  // namespace

TEST(sqlite_reader_refuses_every_write) {
    refuses_every_write(false);  // shared
    refuses_every_write(true);   // snapshot
}

TEST(sqlite_reader_returns_typed_values_and_binds_parameters) {
    const auto dir = scratch("sqlite-values");
    const auto db = dir / "usage.db";
    {
        Writer writer(db, false);
        writer.run("INSERT INTO usage VALUES('m2','claude-x',250,1.25,x'00FF41')");
    }
    std::string error;
    auto reader = SqliteReader::open(db, error);
    CHECK(reader.has_value());

    std::vector<std::vector<SqliteValue>> rows;
    CHECK(reader->query(
        "SELECT id, model, input, cost, note FROM usage WHERE input > ? AND model <> ? ORDER BY id",
        {SqliteValue::of(std::int64_t{150}), SqliteValue::of(std::string("gpt-5"))},
        [&](const std::vector<SqliteValue>& row) {
            rows.push_back(row);
            return true;
        },
        error));
    CHECK_EQ(rows.size(), 1u);
    CHECK(rows[0][0].type == SqliteValue::Type::Text);
    CHECK_EQ(rows[0][1].text, std::string("claude-x"));
    CHECK(rows[0][2].type == SqliteValue::Type::Integer);
    CHECK_EQ(rows[0][2].integer, 250);
    CHECK(rows[0][3].type == SqliteValue::Type::Real);
    CHECK_NEAR(rows[0][3].real, 1.25, 1e-12);
    CHECK_EQ(rows[0][4].text, std::string("\0\xFF"
                                          "A",
                                          3));

    // A row callback that returns false stops the query early.
    int seen = 0;
    CHECK(reader->query(
        "SELECT id FROM usage", {},
        [&](const std::vector<SqliteValue>&) {
            ++seen;
            return false;
        },
        error));
    CHECK_EQ(seen, 1);

    const auto names = reader->columns("usage", error);
    CHECK((names == std::vector<std::string>{"id", "model", "input", "cost", "note"}));
    CHECK(reader->columns("missing", error).empty());
}

TEST(sqlite_open_rejects_missing_and_non_database_files_without_creating_them) {
    const auto dir = scratch("sqlite-bad");
    std::string error;
    CHECK(!SqliteReader::open(dir / "missing.db", error).has_value());
    CHECK(!error.empty());
    CHECK(!std::filesystem::exists(dir / "missing.db"));

    std::ofstream(dir / "notes.db", std::ios::binary) << "not a database at all, just text";
    error.clear();
    CHECK(!SqliteReader::open(dir / "notes.db", error).has_value());
    CHECK_EQ(error, std::string("not a SQLite database"));

    error.clear();
    CHECK(!SqliteReader::open(dir, error).has_value());
    CHECK_EQ(snapshot(dir).size(), 1u);
}

TEST(sqlite_open_handles_unusual_characters_in_the_path) {
    const auto dir = scratch("sqlite-path") / burndot::path_from_utf8("a #1 % b 数据");
    std::filesystem::create_directories(dir);
    const auto db = dir / burndot::path_from_utf8("use#1%20.db");
    Writer(db, true).close();
    const auto before = snapshot(dir);
    std::string error;
    auto reader = SqliteReader::open(db, error);
    CHECK(reader.has_value());
    CHECK_EQ(count_rows(*reader), 1);
    reader.reset();
    CHECK(snapshot(dir) == before);
}

TEST(sqlite_uri_escapes_and_keeps_windows_forms) {
    using burndot::sqlite_uri;
#if defined(_WIN32)
    CHECK_EQ(sqlite_uri(L"C:\\Users\\alice\\a#b?c%d.db", SqliteOpenMode::Shared),
             std::string("file:///C:/Users/alice/a%23b%3Fc%25d.db?mode=ro&readonly_shm=1"));
    CHECK_EQ(sqlite_uri(L"C:\\Users\\alice\\s.db", SqliteOpenMode::Snapshot),
             std::string("file:///C:/Users/alice/s.db?mode=ro&immutable=1"));
    CHECK_EQ(sqlite_uri(L"\\\\server\\share\\s.db", SqliteOpenMode::Shared),
             std::string("file:////server/share/s.db?mode=ro&readonly_shm=1"));
#else
    CHECK_EQ(sqlite_uri("/home/alice/a#b?c%d.db", SqliteOpenMode::Shared),
             std::string("file:///home/alice/a%23b%3Fc%25d.db?mode=ro&readonly_shm=1"));
    CHECK_EQ(sqlite_uri("/home/alice/s.db", SqliteOpenMode::Snapshot),
             std::string("file:///home/alice/s.db?mode=ro&immutable=1"));
#endif
    // A relative path is made absolute first.
    const std::string relative = sqlite_uri("usage.db", SqliteOpenMode::Shared);
    CHECK(relative.rfind("file:///", 0) == 0);
    CHECK(relative.find("/usage.db?mode=ro&readonly_shm=1") != std::string::npos);
}
