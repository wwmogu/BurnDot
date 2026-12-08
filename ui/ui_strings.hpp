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
        {"detailsTokens", "Tokens", "Token"},
        {"detailsWaiting", "The analysis appears when the scan finishes.", "扫描完成后显示分析。"},
        {"detailsFailed", "No analysis: the time zone in Settings is not valid.", "无法分析：设置中的时区无效。"},
        {"detailsTrend", "Daily usage", "每日用量"},
        {"detailsChange", "{p} against the previous {n} days", "较前 {n} 天 {p}"},
        {"detailsNoBefore", "No usage in the previous {n} days to compare with.", "前 {n} 天没有用量，无法比较。"},
        {"detailsSpan", "{from} to {to}", "{from} 至 {to}"},
        {"detailsUnpriced", "Some models have no price, so the cost is incomplete.", "部分模型没有价格，费用不完整。"},
        {"detailsColModel", "Model", "模型"},
        {"detailsColProject", "Project folder", "项目文件夹"},
        {"detailsColShare", "Share", "占比"},
        {"detailsProjects", "Projects", "项目"},
        {"detailsNoProject", "No project", "无项目"},
        {"detailsSessions", "{n} sessions", "{n} 个会话"},
        {"detailsSessionsOne", "1 session", "1 个会话"},
        {"detailsPartialNote", "A highlighted cost leaves out tokens that have no price, so it is too low.",
         "标出颜色的费用不含没有价格的 token，实际会更高。"},
        {"detailsPartialCost", "too low, some tokens have no price", "偏低，部分 token 没有价格"},
        {"detailsCostCache", "Cost and cache", "费用与缓存"},
        {"detailsInput", "Input", "输入"},
        {"detailsOutput", "Output", "输出"},
        // A cost the tool wrote in its own log (Claude Code, Grok Build...): not a kind of token.
        {"detailsLogged", "Logged by tools", "工具记录的费用"},
        {"detailsHitRate", "Cache hit rate: {p} of the prompt came from the cache.",
         "缓存命中率：{p} 的输入来自缓存。"},
        {"detailsSaving", "Cache reads saved about {c} against the fresh input price.",
         "缓存读取比按普通输入价格约省 {c}。"},
        {"detailsLimits", "Weekly limits", "每周额度"},
        {"detailsPace", "At the average pace so far: about {p} by the reset.", "按目前的平均速度，重置时约用到 {p}。"},
        {"detailsRunsOut", "At the average pace so far it runs out in {t}, before the reset.",
         "按目前的平均速度，{t}后用完，早于重置。"},
        {"detailsTooEarly", "Too early in the week to forecast.", "本周期刚开始，暂时无法预测。"}};
    return entries;
}
inline const char* ui_string(std::string_view language, std::string_view key) {
    for (const auto& entry : ui_string_entries())
        if (entry.key == key) return language == "zh" ? entry.zh : entry.en;
    return burndot::tr(language, key);
}
}  // namespace ui
