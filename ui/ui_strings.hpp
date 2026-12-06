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
    static constexpr UiStringEntry entries[] = {
        {"graphicsUnavailable", "Direct2D is not available.", "Direct2D 不可用。"},
        {"claudeFull", "Claude Code", "Claude Code"},
        {"grokFull", "Grok Build", "Grok Build"},
        {"dshFull", "DeepSeek Harness", "DeepSeek Harness"},
        // The Details window.
        {"days90", "90 days", "90 天"},
        {"detailsRange", "Range", "范围"},
        {"detailsShow", "Show", "显示"},
        {"detailsTokens", "Tokens", "令牌"},
        {"detailsWaiting", "The analysis appears when the scan finishes.", "扫描完成后显示分析。"},
        {"detailsTrend", "Daily usage", "每日用量"},
        {"detailsChange", "{p} against the previous {n} days", "较前 {n} 天 {p}"},
        {"detailsNoBefore", "No usage in the previous {n} days to compare with.", "前 {n} 天没有用量，无法比较。"},
        {"detailsSpan", "{from} to {to}", "{from} 至 {to}"},
        {"detailsUnpriced", "Some models have no price, so the cost is incomplete.", "部分模型没有价格，费用不完整。"}};
    return entries;
}
inline const char* ui_string(std::string_view language, std::string_view key) {
    for (const auto& entry : ui_string_entries())
        if (entry.key == key) return language == "zh" ? entry.zh : entry.en;
    return burndot::tr(language, key);
}
}  // namespace ui
