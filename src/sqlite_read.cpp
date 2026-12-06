// Read-only access to another program's SQLite database (burndot_platform). See sqlite_read.hpp.

#include "burndot/sqlite_read.hpp"
#include "burndot/paths.hpp"

#include "sqlite3.h"

#include <array>
#include <fstream>
#include <system_error>
#include <utility>

namespace burndot {

namespace {

// How long a query waits for the program that owns the database to finish a write.
constexpr int kBusyTimeoutMs = 2000;
constexpr int kMaxStatementBytes = 64 * 1024;

enum class Journal { NotSqlite, Rollback, Wal };

// Bytes 18 and 19 of the 100-byte header are the write and read format versions: 2 means WAL.
Journal read_journal(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::array<char, 20> header{};
    if (!input.read(header.data(), static_cast<std::streamsize>(header.size()))) return Journal::NotSqlite;
    static constexpr char kMagic[] = "SQLite format 3";  // followed by a NUL, which kMagic holds too
    for (std::size_t i = 0; i < sizeof(kMagic); ++i)
        if (header[i] != kMagic[i]) return Journal::NotSqlite;
    return header[18] == 2 || header[19] == 2 ? Journal::Wal : Journal::Rollback;
}

bool exists_beside(const std::filesystem::path& path, const char* suffix) {
    std::filesystem::path side = path;
    side += suffix;
    std::error_code error;
    return std::filesystem::exists(side, error);
}

std::string message_of(sqlite3* db, int code) {
    const char* text = db ? sqlite3_errmsg(db) : sqlite3_errstr(code);
    return text ? std::string(text) : std::string("SQLite error ") + std::to_string(code);
}

bool bind(sqlite3_stmt* statement, const std::vector<SqliteValue>& params) {
    for (std::size_t i = 0; i < params.size(); ++i) {
        const int index = static_cast<int>(i) + 1;
        const SqliteValue& value = params[i];
        int code = SQLITE_OK;
        switch (value.type) {
            case SqliteValue::Type::Null:
                code = sqlite3_bind_null(statement, index);
                break;
            case SqliteValue::Type::Integer:
                code = sqlite3_bind_int64(statement, index, value.integer);
                break;
            case SqliteValue::Type::Real:
                code = sqlite3_bind_double(statement, index, value.real);
                break;
            case SqliteValue::Type::Text:
                code = sqlite3_bind_text64(statement, index, value.text.data(), value.text.size(), SQLITE_TRANSIENT,
                                           SQLITE_UTF8);
                break;
        }
        if (code != SQLITE_OK) return false;
    }
    return true;
}

SqliteValue column(sqlite3_stmt* statement, int index) {
    SqliteValue value;
    switch (sqlite3_column_type(statement, index)) {
        case SQLITE_INTEGER:
            value.type = SqliteValue::Type::Integer;
            value.integer = sqlite3_column_int64(statement, index);
            break;
        case SQLITE_FLOAT:
            value.type = SqliteValue::Type::Real;
            value.real = sqlite3_column_double(statement, index);
            break;
        case SQLITE_TEXT:
        case SQLITE_BLOB: {
            value.type = SqliteValue::Type::Text;
            const auto* bytes = static_cast<const char*>(sqlite3_column_blob(statement, index));
            const int size = sqlite3_column_bytes(statement, index);
            if (bytes && size > 0) value.text.assign(bytes, static_cast<std::size_t>(size));
            break;
        }
        default:
            break;
    }
    return value;
}

// True when the statement's first keyword, after whitespace and comments, is SELECT or WITH. Pragmas,
// BEGIN and SAVEPOINT pass sqlite3_stmt_readonly but can switch off query_only or hold a lock past one
// query, so only queries are let through.
bool starts_with_query(std::string_view sql) {
    std::size_t i = 0;
    while (i < sql.size()) {
        const char c = sql[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
            ++i;
        } else if (sql.substr(i, 2) == "--") {
            const auto end = sql.find('\n', i);
            i = end == std::string_view::npos ? sql.size() : end + 1;
        } else if (sql.substr(i, 2) == "/*") {
            const auto end = sql.find("*/", i + 2);
            if (end == std::string_view::npos) return false;
            i = end + 2;
        } else {
            break;
        }
    }
    std::size_t end = i;
    while (end < sql.size() && ((sql[end] >= 'A' && sql[end] <= 'Z') || (sql[end] >= 'a' && sql[end] <= 'z'))) ++end;
    std::string word(sql.substr(i, end - i));
    for (char& c : word)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return word == "SELECT" || word == "WITH";
}

struct Statement {
    sqlite3_stmt* handle = nullptr;
    ~Statement() { sqlite3_finalize(handle); }
};

}  // namespace

struct SqliteReader::Impl {
    sqlite3* db = nullptr;
    SqliteOpenMode mode = SqliteOpenMode::Shared;
    ~Impl() { sqlite3_close_v2(db); }
};

std::string sqlite_uri(const std::filesystem::path& path, SqliteOpenMode mode) {
    std::error_code absolute_error;
    const std::filesystem::path full = path.is_absolute() ? path : std::filesystem::absolute(path, absolute_error);
    std::string text = path_to_utf8(absolute_error ? path : full);
    for (char& c : text)
        if (c == '\\') c = '/';
    std::string uri = "file:";
    // Three slashes: an empty authority, then the path. "/data/a.db" gives file:///data/a.db, "C:/a.db"
    // gives file:///C:/a.db (SQLite drops the slash before a drive letter) and "//server/share/a.db" gives
    // file:////server/share/a.db.
    uri += text.starts_with('/') ? "//" : "///";
    for (const char c : text) {
        if (c == '%' || c == '?' || c == '#') {
            static constexpr char kHex[] = "0123456789ABCDEF";
            const auto byte = static_cast<unsigned char>(c);
            uri += '%';
            uri += kHex[byte >> 4];
            uri += kHex[byte & 0xF];
        } else {
            uri += c;
        }
    }
    // readonly_shm: SQLite opens an existing -shm read-only and never writes it. Without it a reader
    // stores its read mark there, and the first connection after the program has exited resets the file.
    // With no live writer to vouch for the -shm, SQLite reads the -wal into its own memory instead.
    uri += mode == SqliteOpenMode::Snapshot ? "?mode=ro&immutable=1" : "?mode=ro&readonly_shm=1";
    return uri;
}

SqliteReader::SqliteReader(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
SqliteReader::SqliteReader(SqliteReader&& other) noexcept = default;
SqliteReader& SqliteReader::operator=(SqliteReader&& other) noexcept = default;
SqliteReader::~SqliteReader() = default;

SqliteOpenMode SqliteReader::mode() const { return impl_->mode; }

std::optional<SqliteReader> SqliteReader::open(const std::filesystem::path& path, std::string& error) {
    std::error_code fs_error;
    const auto status = std::filesystem::symlink_status(path, fs_error);
    if (fs_error || !std::filesystem::is_regular_file(status)) {
        error = "not a regular file";
        return std::nullopt;
    }
    const Journal journal = read_journal(path);
    if (journal == Journal::NotSqlite) {
        error = "not a SQLite database";
        return std::nullopt;
    }
    auto impl = std::make_unique<Impl>();
    // A WAL database whose program has it open has both side files; a normal read-only connection then
    // shares them. Without them a normal open would create them, so the file is read as a snapshot.
    impl->mode = journal == Journal::Wal && !(exists_beside(path, "-wal") && exists_beside(path, "-shm"))
                     ? SqliteOpenMode::Snapshot
                     : SqliteOpenMode::Shared;
    const std::string uri = sqlite_uri(path, impl->mode);
    const int flags = SQLITE_OPEN_READONLY | SQLITE_OPEN_URI | SQLITE_OPEN_NOFOLLOW | SQLITE_OPEN_PRIVATECACHE;
    int code = sqlite3_open_v2(uri.c_str(), &impl->db, flags, nullptr);
    if (code != SQLITE_OK) {
        error = message_of(impl->db, code);
        return std::nullopt;
    }
    sqlite3* db = impl->db;
    sqlite3_extended_result_codes(db, 1);
    sqlite3_busy_timeout(db, kBusyTimeoutMs);
    // A database is someone else's file: its schema may hold views or triggers that call functions with
    // side effects, so only the core functions run, and nothing can attach another file.
    sqlite3_db_config(db, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
    sqlite3_db_config(db, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr);
    sqlite3_limit(db, SQLITE_LIMIT_ATTACHED, 0);
    sqlite3_limit(db, SQLITE_LIMIT_SQL_LENGTH, kMaxStatementBytes);
    code = sqlite3_exec(db, "PRAGMA query_only=1", nullptr, nullptr, nullptr);
    if (code != SQLITE_OK) {
        error = message_of(db, code);
        return std::nullopt;
    }
    return SqliteReader(std::move(impl));
}

std::vector<std::string> SqliteReader::columns(std::string_view table, std::string& error) {
    std::vector<std::string> names;
    query(
        "SELECT name FROM pragma_table_info(?) ORDER BY cid", {SqliteValue::of(std::string(table))},
        [&names](const std::vector<SqliteValue>& row) {
            names.push_back(row.empty() ? std::string() : row[0].text);
            return true;
        },
        error);
    return names;
}

bool SqliteReader::query(std::string_view sql, const std::vector<SqliteValue>& params, const RowFn& row,
                         std::string& error) {
    sqlite3* db = impl_->db;
    Statement statement;
    const char* tail = nullptr;
    int code = sqlite3_prepare_v2(db, sql.data(), static_cast<int>(sql.size()), &statement.handle, &tail);
    if (code != SQLITE_OK || !statement.handle) {
        error = code != SQLITE_OK ? message_of(db, code) : std::string("empty statement");
        return false;
    }
    if (tail && tail != sql.data() + sql.size()) {
        for (const char* c = tail; c != sql.data() + sql.size(); ++c) {
            if (*c != ' ' && *c != '\t' && *c != '\n' && *c != '\r' && *c != ';') {
                error = "more than one statement";
                return false;
            }
        }
    }
    if (!starts_with_query(sql) || !sqlite3_stmt_readonly(statement.handle)) {
        error = "statement would write";
        return false;
    }
    if (!bind(statement.handle, params)) {
        error = message_of(db, sqlite3_errcode(db));
        return false;
    }
    const int count = sqlite3_column_count(statement.handle);
    std::vector<SqliteValue> values(static_cast<std::size_t>(count));
    while ((code = sqlite3_step(statement.handle)) == SQLITE_ROW) {
        for (int i = 0; i < count; ++i) values[static_cast<std::size_t>(i)] = column(statement.handle, i);
        if (!row(values)) return true;
    }
    if (code != SQLITE_DONE) {
        error = message_of(db, code);
        return false;
    }
    return true;
}

}  // namespace burndot
