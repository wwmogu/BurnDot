#pragma once

// settings.json: the user's choices and how they are loaded and saved.

#include "burndot/source.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace burndot {

struct Settings {
    std::string language = "en";
    std::string cost_mode = "auto";
    std::string timezone = "local";
    std::string start_of_week = "monday";
    std::optional<int> ball_x;
    std::optional<int> ball_y;
    bool always_on_top = true;
    // 40 to 100. Used only while the ball is auto-hidden. Hover, drag, and an open panel stay fully opaque.
    // Applied in memory even when no data folder is selected.
    int opacity_percent = 100;
    // todayCost, todayTokens, or weekCost. A saved "icon" or any other value loads as todayCost.
    std::string ball_face = "todayCost";
    // Bits follow source_registry() mask_bit. A 0.2.2 file that stored 7 still means
    // Claude+Codex+Grok and leaves Pi and DeepSeek Harness off until the user checks them.
    // A missing key uses every current source.
    int ball_sources = kAllSourceMask;
    bool exclude_cn_holidays = false;
};

// Missing file yields defaults and writes nothing.
// default_language is used when settings.json is missing or has no valid language.
Settings load_settings(const std::filesystem::path& data_dir, std::string_view default_language = "en");
// Maps a system locale name such as "zh-CN" or "en_US.UTF-8" to a supported UI language ("zh" or "en").
std::string language_for_locale(std::string_view locale_name);
// Empty data_dir fails and writes nothing.
bool save_settings(const std::filesystem::path& data_dir, const Settings& settings, std::string& error);

}  // namespace burndot
