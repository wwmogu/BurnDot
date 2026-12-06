#pragma once

// Reading single values out of SQLite result rows, for the source parsers that use SqliteTable.

#include "burndot/sqlite_value.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

namespace burndot {

// A token count: a non-negative whole number, or absent (NULL). A REAL holding a whole number is accepted, a
// negative count reads as 0, and anything else (text, a fraction) is refused with nullopt.
inline std::optional<std::optional<std::int64_t>> sqlite_count(const SqliteValue& value) {
    using Count = std::optional<std::int64_t>;
    switch (value.type) {
        case SqliteValue::Type::Null:
            return Count{};
        case SqliteValue::Type::Integer:
            return Count{std::max<std::int64_t>(value.integer, 0)};
        case SqliteValue::Type::Real:
            if (!std::isfinite(value.real) || value.real != std::floor(value.real) || value.real > 9.0e15)
                return std::nullopt;
            return Count{value.real < 0 ? 0 : static_cast<std::int64_t>(value.real)};
        case SqliteValue::Type::Text:
            return std::nullopt;
    }
    return std::nullopt;
}

// A text value without surrounding spaces and tabs; empty for any other type.
inline std::string sqlite_text(const SqliteValue& value) {
    if (value.type != SqliteValue::Type::Text) return {};
    const auto first = value.text.find_first_not_of(" \t");
    if (first == std::string::npos) return {};
    return value.text.substr(first, value.text.find_last_not_of(" \t") - first + 1);
}

// The last folder name of a path written with / or \, ignoring trailing separators.
inline std::string last_folder(const std::string& folder) {
    std::string trimmed = folder;
    while (trimmed.size() > 1 && (trimmed.back() == '/' || trimmed.back() == '\\')) trimmed.pop_back();
    const auto slash = trimmed.find_last_of("/\\");
    return slash == std::string::npos ? trimmed : trimmed.substr(slash + 1);
}

}  // namespace burndot
