#pragma once

// One value of a SQLite result row. Kept apart from sqlite_read.hpp so that a source's row parser in
// burndot_core can take rows without depending on the reader in burndot_platform.

#include <cstdint>
#include <string>
#include <utility>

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

}  // namespace burndot
