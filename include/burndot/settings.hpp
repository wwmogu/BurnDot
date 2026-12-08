#pragma once

// settings.json: the user's choices and how they are loaded and saved.

#include "burndot/source.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace burndot {

// The Theme setting: follow the Windows app mode, or always dark, or always light.
enum class ThemeChoice { System, Dark, Light };

inline ThemeChoice theme_choice_from_name(std::string_view name) {
    if (name == "dark") return ThemeChoice::Dark;
    if (name == "light") return ThemeChoice::Light;
    return ThemeChoice::System;
}

inline const char* theme_choice_name(ThemeChoice choice) {
    switch (choice) {
        case ThemeChoice::Dark:
            return "dark";
        case ThemeChoice::Light:
            return "light";
        case ThemeChoice::System:
            break;
    }
    return "system";
}

// Whether the light palette is used. High contrast still replaces the colours of either palette.
inline bool theme_is_light(ThemeChoice choice, bool system_prefers_light) {
    return choice == ThemeChoice::Light || (choice == ThemeChoice::System && system_prefers_light);
}

struct Settings {
    std::string language = "en";
    std::string cost_mode = "auto";
    std::string timezone = "local";
    std::string start_of_week = "monday";
    std::optional<int> ball_x;
    std::optional<int> ball_y;
    bool always_on_top = true;
    // The idle opacity, 40 to 100 (100: never fade). Used while the ball rests: tucked at an edge, or
    // after kBallIdleMs without interaction. Hover, focus, drag, an open card or menu and high contrast stay
    // fully opaque. Saved as "idleOpacity"; a file with only the older "opacity" key keeps a value under
    // 100 and otherwise starts at 70. Applied in memory even when no data folder is selected.
    int opacity_percent = 70;
    // todayCost, todayTokens, or weekCost. A saved "icon" or any other value loads as todayCost.
    std::string ball_face = "todayCost";
    // The sources the window reads and shows: a source whose bit is off is not scanned at all (#247), and the
    // ball and card leave it out. Bits follow source_registry() mask_bit. A 0.2.2 file that stored 7 still means
    // Claude+Codex+Grok and leaves Pi and DeepSeek Harness off until the user checks them.
    // A missing key uses default_source_mask(): the sources that start on. A source added later is off in
    // every saved mask, since its bit was never set.
    int ball_sources = default_source_mask();
    bool exclude_cn_holidays = false;
    // system, dark, or light. A missing key or any other value loads as system.
    std::string theme = "system";
    // A built-in skin id (see skin_id in skin.hpp) or "local:<id>" for a skin in <data folder>/skins
    // (see normalize_skin_setting). A missing key or any other value loads as bite.
    std::string skin = "bite";
    // Run the official `agy usage --json` for Antigravity's weekly quota (#234). Off unless the user
    // turns it on: it starts agy, which goes online with its own login. Saved as "antigravityQuota".
    bool antigravity_quota = false;
    // Ask the official `codex app-server` for Codex's weekly limit (#235). Off unless the user turns it on:
    // it starts Codex, which goes online with its own login. Saved as "codexQuota".
    bool codex_quota = false;
    // Ask the user's own Claude Code (get_usage) for Claude's weekly limit (#322). Off unless the user turns it
    // on: it starts Claude Code, which goes online with its own login. Saved as "claudeQuota".
    bool claude_quota = false;
};

// Whether going from `before` to `after` changes what a scan reads or reports (the sources turned on, cost
// mode, time zone, week start, language, the holiday rule), so that Settings starts a new scan. The look of
// the ball and the card (theme, skin, face, opacity, always on top) only needs a repaint. The data folder is
// not a Settings field; changing it always rescans.
inline bool settings_need_rescan(const Settings& before, const Settings& after) {
    return before.ball_sources != after.ball_sources || before.cost_mode != after.cost_mode ||
           before.timezone != after.timezone || before.start_of_week != after.start_of_week ||
           before.language != after.language || before.exclude_cn_holidays != after.exclude_cn_holidays;
}

// Whether the window shows `source`'s weekly limit. Claude, Codex and Antigravity show theirs only while their
// live weekly-limit switch is on, whatever wrote the value (logs, the status line or an earlier live check),
// because the user reads the switch as "show it or not" (#344). Other sources have no switch.
inline bool weekly_limit_shown(const Settings& settings, Source source) {
    switch (source) {
        case Source::Claude:
            return settings.claude_quota;
        case Source::Codex:
            return settings.codex_quota;
        case Source::Antigravity:
            return settings.antigravity_quota;
        default:
            return true;
    }
}

// Missing file yields defaults and writes nothing.
// default_language is used when settings.json is missing or has no valid language.
Settings load_settings(const std::filesystem::path& data_dir, std::string_view default_language = "en");
// Maps a system locale name such as "zh-CN" or "en_US.UTF-8" to a supported UI language ("zh" or "en").
std::string language_for_locale(std::string_view locale_name);
// Empty data_dir fails and writes nothing.
bool save_settings(const std::filesystem::path& data_dir, const Settings& settings, std::string& error);

}  // namespace burndot
