#pragma once

// Read-only access to another program's SQLite database (burndot_platform). Some agents keep their
// usage in SQLite instead of log files. BurnDot only reads them: it never writes, never changes a
// database's journal mode, takes no lock longer than one query, and never creates a file beside the
// database (no -wal, -shm or -journal of its own).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

// One column value of a result row. A BLOB comes back as Text holding its bytes.
struct SqliteValue {
    enum class Type { Null, Integer, Real, Text };
    Type type = Type::Null;
    std::int64_t integer = 0;
    double real = 0;
    std::string text;

    static SqliteValue of(std::int64_t value) { return {Type::Integer, value, 0, {}}; }
    static SqliteValue of(std::string value) { return {Type::Text, 0, 0, std::move(value)}; }
};

// How a database was opened. Chosen from the file header and the files beside it, so that a read never
// creates a file:
// - Shared: a normal read-only connection with SQLite's locks. Used for a rollback-journal database,
//   and for a WAL database whose -wal and -shm files exist (its program has it open, or left them).
// - Snapshot: `immutable=1`, no locks and no side files. Used for a WAL database without -wal or -shm:
//   all of its data is in the main file, and a normal open would create both side files and leave them.
//   If the program opens and writes the database during a read, the read may fail or miss the newest
//   rows; the next scan reads it again.
enum class SqliteOpenMode { Shared, Snapshot };

class SqliteReader {
public:
    // Opens path read-only. Returns nothing, with a short reason in error, when the file is missing, is
    // not a SQLite database, or cannot be opened. Never creates the file.
    static std::optional<SqliteReader> open(const std::filesystem::path& path, std::string& error);

    SqliteReader(SqliteReader&& other) noexcept;
    SqliteReader& operator=(SqliteReader&& other) noexcept;
    SqliteReader(const SqliteReader&) = delete;
    SqliteReader& operator=(const SqliteReader&) = delete;
    ~SqliteReader();

    SqliteOpenMode mode() const;

    // The column names of a table, in order. Empty when the table does not exist, so a source can check
    // the schema it knows before it queries.
    std::vector<std::string> columns(std::string_view table, std::string& error);

    // Runs one read-only statement with ? parameters bound in order, and calls row for each result row
    // until it returns false. A statement that would write is refused before it runs. Returns false, with
    // a short reason in error, when the statement fails.
    using RowFn = std::function<bool(const std::vector<SqliteValue>& row)>;
    bool query(std::string_view sql, const std::vector<SqliteValue>& params, const RowFn& row, std::string& error);

private:
    struct Impl;
    explicit SqliteReader(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// The `file:` URI that SQLite opens for path, with `mode=ro` and, for a snapshot, `immutable=1`.
// Exposed for tests: '%', '?' and '#' are escaped, and Windows drive and UNC paths keep their form.
std::string sqlite_uri(const std::filesystem::path& path, SqliteOpenMode mode);

}  // namespace burndot
