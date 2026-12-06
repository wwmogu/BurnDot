#pragma once

// One value of a SQLite result row, and the read-only view of a database that a source's own queries use.
// Kept apart from sqlite_read.hpp so that a source's parser in burndot_core can take rows and run queries
// without depending on the reader in burndot_platform.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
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

// An open, read-only database, as burndot_platform's SqliteReader serves it to a source (SourceDbFn).
class SqliteSource {
public:
    using RowFn = std::function<bool(const std::vector<SqliteValue>& row)>;
    virtual ~SqliteSource() = default;
    // The column names of a table, in order; empty when the table does not exist.
    virtual std::vector<std::string> columns(std::string_view table, std::string& error) = 0;
    // Runs one read-only statement and calls row for each result row until it returns false. A statement
    // that would write is refused. Returns false, with a short reason in error, when the statement fails.
    virtual bool query(std::string_view sql, const RowFn& row, std::string& error) = 0;
};

}  // namespace burndot
