#pragma once
#include "burndot/burndot.hpp"
namespace ui {
inline const char* ui_string(std::string_view language, std::string_view key) {
    struct Entry {
        std::string_view key;
        const char* en;
        const char* zh;
    };
    static constexpr Entry entries[] = {{"healthFailed", "Failed", "失败"},
                                        {"rawDiagnostics", "Show raw diagnostics", "显示原始诊断文本"},
                                        {"graphicsUnavailable", "Direct2D is not available.", "Direct2D 不可用。"},
                                        {"issueTitle", "BurnDot problem report", "BurnDot 问题报告"},
                                        {"claudeFull", "Claude Code", "Claude Code"},
                                        {"grokFull", "Grok Build", "Grok Build"},
                                        {"dshFull", "DeepSeek Harness", "DeepSeek Harness"}};
    for (const auto& entry : entries)
        if (entry.key == key) return language == "zh" ? entry.zh : entry.en;
    return burndot::tr(language, key);
}
}  // namespace ui
