#pragma once

// Reading single values out of SQLite result rows, for the source parsers that use SqliteTable.

#include "burndot/sqlite_value.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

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

// SQL for one result column that reads several fields of a JSON column at once: a JSON array with one value per
// path (null where the field is missing), or NULL when the column is not valid JSON. SQLite parses a JSON value
// once per row for all of its json_extract calls, but json_valid parses it again on every call, so guarding each
// field with its own json_valid validated a row once per field, the main cost of reading a large database
// (#298). Here it is validated once and parsed once. Paths are BurnDot's own constants, written as SQL strings.
inline std::string sqlite_json_fields(std::string_view column, std::span<const char* const> paths) {
    const std::string name(column);
    std::string sql = "CASE WHEN json_valid(" + name + ") THEN json_extract(" + name;
    for (const char* path : paths) sql += std::string(", '") + path + "'";
    // With a single path json_extract returns the bare value instead of an array, so it is asked for twice.
    if (paths.size() == 1) sql += std::string(", '") + paths[0] + "'";
    return sql + ") END";
}

// The values of a sqlite_json_fields column, typed as json_extract with that one path would return them: null
// as NULL, true and false as 1 and 0, a whole number as INTEGER (REAL when it does not fit), any other number
// as REAL, a string as its text, an object or array as its JSON text. nullopt when the column is NULL (the JSON
// was not valid) or does not hold count values.
inline std::optional<std::vector<SqliteValue>> sqlite_json_values(const SqliteValue& fields, std::size_t count) {
    if (fields.type != SqliteValue::Type::Text) return std::nullopt;
    YyDoc doc = parse_json(fields.text);
    yyjson_val* array = doc.root();
    const std::size_t expected = count == 1 ? 2 : count;
    if (!array || !yyjson_is_arr(array) || yyjson_arr_size(array) != expected) return std::nullopt;
    std::vector<SqliteValue> values(count);
    for (std::size_t i = 0; i < count; ++i) {
        yyjson_val* item = yyjson_arr_get(array, i);
        SqliteValue& value = values[i];
        if (yyjson_is_bool(item)) {
            value = SqliteValue::of(std::int64_t{yyjson_get_bool(item) ? 1 : 0});
        } else if (yyjson_is_sint(item)) {
            value = SqliteValue::of(std::int64_t{yyjson_get_sint(item)});
        } else if (yyjson_is_uint(item)) {
            const std::uint64_t whole = yyjson_get_uint(item);
            if (whole <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                value = SqliteValue::of(static_cast<std::int64_t>(whole));
            } else {
                value.type = SqliteValue::Type::Real;
                value.real = static_cast<double>(whole);
            }
        } else if (yyjson_is_real(item)) {
            value.type = SqliteValue::Type::Real;
            value.real = yyjson_get_real(item);
        } else if (yyjson_is_str(item)) {
            value = SqliteValue::of(std::string(yyjson_get_str(item), yyjson_get_len(item)));
        } else if (yyjson_is_arr(item) || yyjson_is_obj(item)) {
            std::size_t length = 0;
            char* text = yyjson_val_write(item, YYJSON_WRITE_ALLOW_INVALID_UNICODE, &length);
            if (text) {
                value = SqliteValue::of(std::string(text, length));
                std::free(text);
            }
        }
    }
    return values;
}

}  // namespace burndot
