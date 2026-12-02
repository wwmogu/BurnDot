#pragma once

// Timezone combobox filter. Prefix matches come first, then other substring
// matches. Comparison is ASCII case-insensitive. An empty query keeps the
// caller's order, so the system label can stay first.

#include <string>
#include <string_view>
#include <vector>

namespace burndot {

inline std::string zone_ascii_lower(std::string_view text) {
    std::string out(text);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

inline bool zone_prefix_match(std::string_view lowered_name, std::string_view lowered_query) {
    if (lowered_query.empty()) return true;
    if (lowered_name.size() >= lowered_query.size() && lowered_name.substr(0, lowered_query.size()) == lowered_query)
        return true;
    for (std::size_t i = 0; i < lowered_name.size(); ++i) {
        if (lowered_name[i] != '/') continue;
        const std::string_view rest = lowered_name.substr(i + 1);
        if (rest.size() >= lowered_query.size() && rest.substr(0, lowered_query.size()) == lowered_query) return true;
    }
    return false;
}

inline std::vector<std::string> filter_zones(std::string_view query, const std::vector<std::string>& names) {
    const std::string lowered_query = zone_ascii_lower(query);
    if (lowered_query.empty()) return names;
    std::vector<std::string> prefix;
    std::vector<std::string> substring;
    for (const auto& name : names) {
        const std::string lowered = zone_ascii_lower(name);
        if (lowered.find(lowered_query) == std::string::npos) continue;
        if (zone_prefix_match(lowered, lowered_query))
            prefix.push_back(name);
        else
            substring.push_back(name);
    }
    prefix.insert(prefix.end(), substring.begin(), substring.end());
    return prefix;
}

}  // namespace burndot
