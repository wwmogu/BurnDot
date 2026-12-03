#pragma once
#include "burndot/skin.hpp"
#include <windows.h>

namespace ui {
using Role = burndot::SkinRole;
}

namespace ui::theme {
// The skin in use: a built-in skin or one read from a skin.json. burndot.exe sets it from the Skin
// setting; burndot_card_shots sets it for each picture. BITE until set. Painters read its colours and
// metrics on every paint, so a local skin with style pixel and a mark draws exactly like the built-in.
inline burndot::Skin skin = burndot::builtin_skin();
inline void use_skin(const burndot::Skin& next) { skin = next; }
inline void use_skin(burndot::SkinChoice choice) { use_skin(burndot::builtin_skin(choice)); }

inline constexpr int ball_dip = 64;
inline constexpr int shadow = 14;

inline const wchar_t* family(bool chinese) { return chinese ? L"Microsoft YaHei UI" : L"Segoe UI"; }

inline bool high_contrast() {
    HIGHCONTRASTW info{};
    info.cbSize = sizeof(info);
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(info), &info, 0)) return false;
    return (info.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

inline unsigned system_rgb(int id) {
    const COLORREF color = GetSysColor(id);
    return (static_cast<unsigned>(color & 0xFF) << 16) | static_cast<unsigned>(color & 0xFF00) |
           static_cast<unsigned>((color >> 16) & 0xFF);
}

// Whether the Windows app mode is light (Settings > Personalization > Colors). Only reads the
// registry. Dark when the value is missing or cannot be read.
inline bool system_prefers_light() {
    DWORD value = 0;
    DWORD size = sizeof(value);
    const LSTATUS status =
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return status == ERROR_SUCCESS && value != 0;
}

// The palette in use. burndot.exe sets it from system_prefers_light() at start and when Windows
// announces a theme change; burndot_card_shots sets it for each picture. Dark until set.
inline bool light_palette = false;
inline void use_light(bool light) { light_palette = light; }
inline bool light() { return light_palette; }
inline const burndot::SkinPalette& palette() { return light_palette ? skin.light : skin.dark; }

// The colour of a role as 0xRRGGBB. High contrast replaces roles with system colours.
inline unsigned color(Role role) {
    if (high_contrast()) {
        switch (burndot::high_contrast_color(role)) {
            case burndot::HighContrastColor::Window:
                return system_rgb(COLOR_WINDOW);
            case burndot::HighContrastColor::WindowText:
                return system_rgb(COLOR_WINDOWTEXT);
            case burndot::HighContrastColor::Highlight:
                return system_rgb(COLOR_HIGHLIGHT);
            case burndot::HighContrastColor::HotLight:
                return system_rgb(COLOR_HOTLIGHT);
            case burndot::HighContrastColor::None:
                break;
        }
    }
    return palette()[role];
}

// The colour of a role as a GDI COLORREF, for native controls.
inline COLORREF colorref(Role role) {
    const unsigned rgb = color(role);
    return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

inline bool client_animation() {
    BOOL enabled = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) return true;
    return enabled != FALSE;
}
}  // namespace ui::theme
