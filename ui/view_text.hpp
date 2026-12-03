#pragma once
#include "burndot/geometry.hpp"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
namespace ui {
inline std::string money_full(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), value == 0 || std::fabs(value) >= 0.01 ? "$%.2f" : "$%.4f", value);
    return buffer;
}
inline std::string money_short(double value) {
    if (std::fabs(value) >= 1000.0)
        return "$" + burndot::compact_count(static_cast<std::int64_t>(std::llround(value)));
    return money_full(value);
}
inline std::string grouped(std::int64_t value) {
    std::string s = std::to_string(value);
    const auto start = static_cast<std::size_t>(value < 0 ? 1 : 0);
    for (std::size_t end = s.size(); end > start + 3; end -= 3) s.insert(end - 3, 1, ',');
    return s;
}
inline std::string ymd_text(int key) {
    if (key <= 0) return {};
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d", key / 10000, (key / 100) % 100, key % 100);
    return buffer;
}
}  // namespace ui
