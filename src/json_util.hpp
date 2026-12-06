#pragma once

#include "yyjson.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace burndot {

template <typename Fn>
void for_each_line(std::string_view text, Fn&& fn) {
    std::size_t index = 0;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        index = 3;
    }
    int line = 1;
    while (index < text.size()) {
        std::size_t end = index;
        while (end < text.size() && text[end] != '\n') ++end;
        std::string_view row = text.substr(index, end - index);
        if (!row.empty() && row.back() == '\r') row.remove_suffix(1);
        if (!row.empty()) fn(line, row);
        ++line;
        index = end < text.size() ? end + 1 : end;
    }
}

struct YyDoc {
    yyjson_doc* doc = nullptr;
    explicit YyDoc(yyjson_doc* pointer) : doc(pointer) {}
    ~YyDoc() {
        if (doc) yyjson_doc_free(doc);
    }
    YyDoc(const YyDoc&) = delete;
    YyDoc& operator=(const YyDoc&) = delete;
    YyDoc(YyDoc&& other) noexcept : doc(other.doc) { other.doc = nullptr; }
    yyjson_val* root() const { return doc ? yyjson_doc_get_root(doc) : nullptr; }
};

inline bool json_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// Reads one JSON value and requires the rest of the line to be empty or JSON whitespace.
// Trailing junk is a failed parse, not a usable prefix.
inline YyDoc parse_json(std::string_view text) {
    if (text.empty()) return YyDoc(nullptr);
    yyjson_doc* doc =
        yyjson_read(text.data(), text.size(), YYJSON_READ_ALLOW_INVALID_UNICODE | YYJSON_READ_STOP_WHEN_DONE);
    if (!doc) return YyDoc(nullptr);
    const std::size_t used = yyjson_doc_get_read_size(doc);
    for (std::size_t i = used; i < text.size(); ++i) {
        if (!json_space(text[i])) {
            yyjson_doc_free(doc);
            return YyDoc(nullptr);
        }
    }
    return YyDoc(doc);
}

inline yyjson_val* jobj(yyjson_val* object, const char* key) {
    if (!object || !yyjson_is_obj(object) || !key) return nullptr;
    return yyjson_obj_get(object, key);
}

inline const char* jstr(yyjson_val* object, const char* key) {
    yyjson_val* value = jobj(object, key);
    if (!value || !yyjson_is_str(value)) return nullptr;
    return yyjson_get_str(value);
}

// Integers that fit in int64, including a real that is an exact integer in range.
// Out-of-range, non-finite, and fractional values are not a number. No conversion is attempted.
inline std::optional<std::int64_t> jint(yyjson_val* value) {
    if (!value || yyjson_is_null(value)) return std::nullopt;
    if (yyjson_is_sint(value)) return yyjson_get_sint(value);
    if (yyjson_is_uint(value)) {
        const auto number = yyjson_get_uint(value);
        if (number > static_cast<std::uint64_t>(INT64_MAX)) return std::nullopt;
        return static_cast<std::int64_t>(number);
    }
    if (yyjson_is_real(value)) {
        const double number = yyjson_get_real(value);
        if (!std::isfinite(number)) return std::nullopt;
        if (number < static_cast<double>(INT64_MIN) || number >= 9223372036854775808.0) return std::nullopt;
        const double whole = std::trunc(number);
        if (whole != number) return std::nullopt;
        return static_cast<std::int64_t>(whole);
    }
    return std::nullopt;
}

inline std::optional<std::int64_t> jint_key(yyjson_val* object, const char* key) { return jint(jobj(object, key)); }

inline std::optional<double> jreal(yyjson_val* value) {
    if (!value || yyjson_is_null(value)) return std::nullopt;
    if (yyjson_is_real(value)) return yyjson_get_real(value);
    if (yyjson_is_sint(value)) return static_cast<double>(yyjson_get_sint(value));
    if (yyjson_is_uint(value)) return static_cast<double>(yyjson_get_uint(value));
    return std::nullopt;
}

inline std::optional<double> jreal_key(yyjson_val* object, const char* key) { return jreal(jobj(object, key)); }

inline bool jbool(yyjson_val* object, const char* key, bool fallback = false) {
    yyjson_val* value = jobj(object, key);
    if (!value || !yyjson_is_bool(value)) return fallback;
    return yyjson_get_bool(value);
}

inline std::int64_t nonneg(std::optional<std::int64_t> value) {
    if (!value || *value < 0) return 0;
    return *value;
}

// True when every number directly on the object is a supported int64.
// Nested objects (a cost breakdown, for example) are not token counts.
inline bool object_counts_ok(yyjson_val* object) {
    if (!object || !yyjson_is_obj(object)) return true;
    yyjson_obj_iter iter;
    yyjson_obj_iter_init(object, &iter);
    yyjson_val* key = nullptr;
    while ((key = yyjson_obj_iter_next(&iter))) {
        yyjson_val* value = yyjson_obj_iter_get_val(key);
        if (!value || yyjson_is_null(value) || yyjson_is_obj(value) || yyjson_is_arr(value) || yyjson_is_str(value) ||
            yyjson_is_bool(value)) {
            continue;
        }
        if (!jint(value)) return false;
    }
    return true;
}

// True when each named count is a supported int64 or absent. For usage objects that also carry a
// fractional credit or cost beside the counts, which object_counts_ok would refuse.
inline bool named_counts_ok(yyjson_val* object, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        yyjson_val* value = jobj(object, key);
        if (value && !yyjson_is_null(value) && !jint(value)) return false;
    }
    return true;
}

inline bool checked_add(std::int64_t& acc, std::int64_t amount) {
    if (amount > 0 && acc > std::numeric_limits<std::int64_t>::max() - amount) return false;
    if (amount < 0 && acc < std::numeric_limits<std::int64_t>::min() - amount) return false;
    acc += amount;
    return true;
}

}  // namespace burndot
