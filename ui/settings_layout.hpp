#pragma once
// Shared by settings_window.cpp (the window) and settings_pages.cpp (what each page shows): the window's
// layout in DIPs and its control ids. Internal to the Settings window.
#include "burndot/panel_layout.hpp"
#include "burndot/source.hpp"

#include <initializer_list>
#include <string>
#include <string_view>

namespace ui::settings_detail {
using burndot::DipRect;

// The window's client area and its parts, in DIPs.
inline constexpr int kWidth = 640, kHeight = 480;
inline constexpr int kNavWidth = 180;  // the page list, left
inline constexpr int kBarHeight = 56;  // the bottom bar: status line and Close
inline constexpr int kLeft = kNavWidth + 24, kRight = kWidth - 24;
inline constexpr int kFieldX = kLeft + 180, kFieldW = kRight - kFieldX;
// The skin tiles on the Ball page: three to a row across the page.
inline constexpr int kTileW = 132, kTileH = 104, kTileGap = 8;
inline constexpr int kRow = 32, kStep = 44;
inline constexpr int kGap = 12;  // from the ball and card

// Control ids, unique in the window. The pages are 1-5 in Tab order.
inline constexpr int kPageBase = 1;
inline constexpr int kClose = 9;
inline constexpr int kLanguage = 10;
inline constexpr int kWeekStart = 11;
inline constexpr int kTheme = 12;
inline constexpr int kSkin = 13;
inline constexpr int kBallFace = 14;
inline constexpr int kOpacity = 15;
inline constexpr int kAlwaysOnTop = 16;
inline constexpr int kCostMode = 17;
inline constexpr int kHolidays = 18;
inline constexpr int kUpdatePrices = 19;
inline constexpr int kBrowse = 20;
inline constexpr int kRescan = 21;
inline constexpr int kReport = 22;
inline constexpr int kAgyQuota = 23;
inline constexpr int kCodexQuota = 24;
inline constexpr int kClaudeQuota = 25;
inline constexpr int kHeader = 60;
inline constexpr int kVendorBase = 70;  // the Pricing page's section headers
inline constexpr int kZoneBox = 100;  // the native time zone box
inline constexpr int kOpenSkins = 101;
inline constexpr int kSourceBase = 200;      // "Show on ball", one per source, in Source order
inline constexpr int kSourceOpenBase = 240;  // the source's expander, one per source
inline constexpr int kSkinTileBase = 1000;   // one tile per skin in the Skin list, in list order
static_assert(kSourceBase + burndot::kMaxSourceCount <= kSourceOpenBase, "source ids overlap");
static_assert(kSourceOpenBase + burndot::kMaxSourceCount <= kSkinTileBase, "source ids overlap the skin tiles");

inline std::wstring fill(std::wstring text, std::wstring_view key, const std::wstring& value) {
    const auto at = text.find(key);
    if (at != std::wstring::npos) text.replace(at, key.size(), value);
    return text;
}
inline int choice_of(std::string_view value, std::initializer_list<std::string_view> names) {
    int i = 0;
    for (const auto name : names) {
        if (value == name) return i;
        ++i;
    }
    return 0;
}
inline const char* const kFaces[] = {"todayCost", "todayTokens", "weekCost"};
inline const char* const kThemes[] = {"system", "dark", "light"};
}  // namespace ui::settings_detail
