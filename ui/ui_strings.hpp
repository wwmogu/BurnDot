#pragma once
#include "burndot/i18n.hpp"

#include <span>
#include <string_view>

namespace ui {
// Strings only the window shows, beside burndot::tr's table. The localization test checks each entry.
struct UiStringEntry {
    std::string_view key;
    const char* en;
    const char* zh;
};
inline std::span<const UiStringEntry> ui_string_entries() {
    static constexpr UiStringEntry entries[] = {{"graphicsUnavailable", "Direct2D is not available.", "Direct2D 不可用。"},
                                                {"claudeFull", "Claude Code", "Claude Code"},
                                                {"grokFull", "Grok Build", "Grok Build"},
                                                {"dshFull", "DeepSeek Harness", "DeepSeek Harness"}};
    return entries;
}
inline const char* ui_string(std::string_view language, std::string_view key) {
    for (const auto& entry : ui_string_entries())
        if (entry.key == key) return language == "zh" ? entry.zh : entry.en;
    return burndot::tr(language, key);
}
}  // namespace ui
