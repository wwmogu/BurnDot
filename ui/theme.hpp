#pragma once
#include <windows.h>

namespace ui::theme {
inline constexpr unsigned card = 0x161D27;
inline constexpr unsigned ball = 0x1B2430;
inline constexpr unsigned line = 0x2C3848;
inline constexpr unsigned ink = 0xF4F1EA;
inline constexpr unsigned muted = 0x9AA4B2;
inline constexpr unsigned accent = 0xE0A106;
inline constexpr unsigned good = 0x3DDC97;
inline constexpr unsigned bad = 0xE85D4C;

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

// High contrast keeps the source colours and replaces the card palette with system colours.
inline unsigned adapt(unsigned rgb) {
    if (!high_contrast()) return rgb;
    if (rgb == card || rgb == ball) return system_rgb(COLOR_WINDOW);
    if (rgb == ink || rgb == muted || rgb == line) return system_rgb(COLOR_WINDOWTEXT);
    if (rgb == accent || rgb == good) return system_rgb(COLOR_HIGHLIGHT);
    if (rgb == bad) return system_rgb(COLOR_HOTLIGHT);
    return rgb;
}

inline bool client_animation() {
    BOOL enabled = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) return true;
    return enabled != FALSE;
}
}  // namespace ui::theme
