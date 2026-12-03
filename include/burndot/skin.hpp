#pragma once

// The skin: the colours and the few sizes the ball and card painters read. Pure data, no Win32
// types, so the UI and the tests share it. Painters ask for a colour by role, never by RGB value.
// Skins are not loaded from files yet; builtin_skin() is the only one.

#include "burndot/source.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace burndot {

// Semantic colour roles. The skin design names them surface, surfaceRaised, border, ink, inkMuted,
// accent, focus, chartBar, success, warning, error and source.{claude,codex,grok,pi,dsh}.
enum class SkinRole : std::uint8_t {
    Surface,        // card and dialog background; text on a selected control
    SurfaceRaised,  // the ball face
    Border,         // card outline, control outlines, tracks, separators
    Ink,            // primary text
    InkMuted,       // secondary text
    Accent,         // selected controls, links, progress
    Focus,          // keyboard focus ring
    ChartBar,       // bars in the daily chart
    Success,        // healthy scan
    Warning,        // partial data, unknown price
    Error,          // failed scan
    SourceClaude,   // one colour per source, in Source order
    SourceCodex,
    SourceGrok,
    SourcePi,
    SourceDsh,
};
inline constexpr std::size_t kSkinRoleCount = static_cast<std::size_t>(SkinRole::SourceDsh) + 1;
static_assert(kSourceCount == 5, "add a Source* role for each new source");

inline constexpr SkinRole source_role(Source source) {
    return static_cast<SkinRole>(static_cast<int>(SkinRole::SourceClaude) + static_cast<int>(source));
}

// How shapes are drawn. Only Smooth is implemented; Pixel is reserved and draws like Smooth.
enum class SkinStyle : std::uint8_t { Smooth, Pixel };

// Opaque 0xRRGGBB colours indexed by role.
struct SkinPalette {
    std::array<std::uint32_t, kSkinRoleCount> rgb{};

    constexpr std::uint32_t operator[](SkinRole role) const { return rgb[static_cast<std::size_t>(role)]; }
    constexpr void set(SkinRole role, std::uint32_t value) { rgb[static_cast<std::size_t>(role)] = value; }
};

// Sizes in DIPs. The file format will take whole DIPs (cardRadius 0-16, controlRadius 0-8,
// ballRimWidth 1-3); the built-in skin keeps today's 2.5 DIP ball rim, so the values are float.
struct SkinMetrics {
    float card_radius = 0;     // cardRadius: the card body and its shadow
    float control_radius = 0;  // controlRadius: buttons, pills, segments
    float ball_rim_width = 0;  // ballRimWidth: the ring around the ball
};

struct Skin {
    SkinStyle style = SkinStyle::Smooth;
    SkinPalette dark;
    SkinPalette light;
    SkinMetrics metrics;
};

// The built-in skin reproduces the look BurnDot has had so far.
inline constexpr Skin builtin_skin() {
    SkinPalette dark;
    dark.set(SkinRole::Surface, 0x161D27);
    dark.set(SkinRole::SurfaceRaised, 0x1B2430);
    dark.set(SkinRole::Border, 0x2C3848);
    dark.set(SkinRole::Ink, 0xF4F1EA);
    dark.set(SkinRole::InkMuted, 0x9AA4B2);
    dark.set(SkinRole::Accent, 0xE0A106);
    dark.set(SkinRole::Focus, 0xF4F1EA);
    dark.set(SkinRole::ChartBar, 0xE0A106);
    dark.set(SkinRole::Success, 0x3DDC97);
    dark.set(SkinRole::Warning, 0xE0A106);
    dark.set(SkinRole::Error, 0xE85D4C);
    dark.set(SkinRole::SourceClaude, 0xE08A5A);
    dark.set(SkinRole::SourceCodex, 0x3DDC97);
    dark.set(SkinRole::SourceGrok, 0x8B93F5);
    dark.set(SkinRole::SourcePi, 0x5BC0EB);
    dark.set(SkinRole::SourceDsh, 0xF2A2C0);
    Skin skin;
    skin.dark = dark;
    // BurnDot does not follow the system light theme yet, so light equals dark until it does.
    skin.light = dark;
    skin.metrics = {16, 6, 2.5f};
    return skin;
}

// The system colour that replaces a role while Windows high contrast is on. None keeps the skin colour.
enum class HighContrastColor : std::uint8_t { None, Window, WindowText, Highlight, HotLight };

inline constexpr HighContrastColor high_contrast_color(SkinRole role) {
    using H = HighContrastColor;
    switch (role) {
        case SkinRole::Surface:
        case SkinRole::SurfaceRaised:
            return H::Window;
        case SkinRole::Border:
        case SkinRole::Ink:
        case SkinRole::InkMuted:
        case SkinRole::Focus:
            return H::WindowText;
        case SkinRole::Accent:
        case SkinRole::ChartBar:
        case SkinRole::Success:
        case SkinRole::Warning:
            return H::Highlight;
        case SkinRole::Error:
            return H::HotLight;
        // Before roles existed, high contrast matched colours by value, and Codex's colour equalled
        // the success colour, so Codex took the highlight colour. Kept so this change draws nothing new.
        case SkinRole::SourceCodex:
            return H::Highlight;
        default:
            return H::None;
    }
}
}  // namespace burndot
