#pragma once
#include "burndot/skin.hpp"
#include <windows.h>

namespace ui {
using Role = burndot::SkinRole;
}

namespace ui::theme {
inline constexpr burndot::Skin skin = burndot::builtin_skin();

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

// The dark palette until BurnDot follows the system light theme.
inline const burndot::SkinPalette& palette() { return skin.dark; }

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

inline bool client_animation() {
    BOOL enabled = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) return true;
    return enabled != FALSE;
}
}  // namespace ui::theme
