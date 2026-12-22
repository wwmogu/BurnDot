#pragma once

// The skin: the colours and the few sizes the ball and card painters read. Pure data, no Win32
// types, so the UI and the tests share it. Painters ask for a colour by role, never by RGB value.
// The built-in skins are BITE (the default) and Pixel. A local skin is a skin.json file in the data
// folder (skin_file.hpp reads its text, skin_store.hpp finds and opens it); the Skin setting names it
// as "local:<id>".

#include "burndot/source.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace burndot {

// Semantic colour roles. The skin design names them surface, surfaceRaised, border, ink, inkMuted,
// accent, focus, chartBar, success, warning, error,
// source.{claude,codex,grok,pi,dsh,antigravity,gemini,copilot,hermes,qwen,kimi,amp,droid,codebuff,cline,goose,opencode,kilo,zcode,openclaw,omp,devin,mux,zed,forge,vibe,minimax}
// and ballRim.
enum class SkinRole : std::uint8_t {
    Surface,        // card, dialog and ball background; text on a selected control
    SurfaceRaised,  // native edit, list and static fields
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
    SourceAntigravity,
    SourceGemini,
    SourceCopilot,
    SourceHermes,
    SourceQwen,
    SourceKimi,
    SourceAmp,
    SourceDroid,
    SourceCodebuff,
    SourceCline,
    SourceGoose,
    SourceOpenCode,
    SourceKilo,
    SourceZCode,
    SourceOpenClaw,
    SourceOmp,
    SourceDevin,
    SourceMux,
    SourceZed,
    SourceForge,
    SourceMistralVibe,
    SourceMiniMax,
    BallRim,  // the hairline around the ball, which must stand out from the desktop behind it
};
inline constexpr std::size_t kSkinRoleCount = static_cast<std::size_t>(SkinRole::BallRim) + 1;
static_assert(kSourceCount == 27, "add a Source* role for each new source");

inline constexpr SkinRole source_role(Source source) {
    return static_cast<SkinRole>(static_cast<int>(SkinRole::SourceClaude) + static_cast<int>(source));
}

// How shapes are drawn. Pixel draws the ball and the card's shapes from square cells on whole device
// pixels, with anti-aliasing off; text stays in the system fonts.
enum class SkinStyle : std::uint8_t { Smooth, Pixel };

// A skin's own mark: a square on/off mask of cells, drawn in the accent role where the BITE mark
// would be. `size` is 0 (no mask: the BITE mark is drawn), 8 or 16.
struct SkinMark {
    static constexpr int kMaxSize = 16;
    int size = 0;
    // Bit (size - 1 - x) of rows[y] is the cell in column x of row y.
    std::array<std::uint16_t, kMaxSize> rows{};

    constexpr bool empty() const { return size == 0; }
    constexpr bool operator==(const SkinMark&) const = default;
    constexpr bool on(int x, int y) const {
        if (x < 0 || y < 0 || x >= size || y >= size) return false;
        return ((rows[static_cast<std::size_t>(y)] >> (size - 1 - x)) & 1u) != 0;
    }
};

// Reads a mark from rows of '#' (on) and '.' (off) separated by '\n'. Empty unless there are 8 or 16
// rows, every row has as many cells as there are rows, only '#' and '.' appear, and at least one
// cell is on.
inline constexpr std::optional<SkinMark> skin_mark_from_rows(std::string_view text) {
    SkinMark mark;
    int y = 0, x = 0, width = -1;
    bool any = false;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        const char c = i < text.size() ? text[i] : '\n';
        if (c == '\n') {
            if (width < 0) width = x;
            if (x != width || y >= SkinMark::kMaxSize) return std::nullopt;
            ++y;
            x = 0;
            continue;
        }
        if ((c != '#' && c != '.') || x >= SkinMark::kMaxSize) return std::nullopt;
        if (c == '#') any = true;
        if (y < SkinMark::kMaxSize)
            mark.rows[static_cast<std::size_t>(y)] =
                static_cast<std::uint16_t>((mark.rows[static_cast<std::size_t>(y)] << 1) | (c == '#' ? 1 : 0));
        ++x;
    }
    if (y != width || (y != 8 && y != 16) || !any) return std::nullopt;
    mark.size = y;
    return mark;
}

// Opaque 0xRRGGBB colours indexed by role.
struct SkinPalette {
    std::array<std::uint32_t, kSkinRoleCount> rgb{};

    constexpr std::uint32_t operator[](SkinRole role) const { return rgb[static_cast<std::size_t>(role)]; }
    constexpr void set(SkinRole role, std::uint32_t value) { rgb[static_cast<std::size_t>(role)] = value; }
    constexpr bool operator==(const SkinPalette&) const = default;
};

// Sizes in DIPs. The file format will take whole DIPs (cardRadius 0-16, controlRadius 0-8,
// ballRimWidth 1-3); the painters take them as float.
struct SkinMetrics {
    float card_radius = 0;     // cardRadius: the card body and its shadow
    float control_radius = 0;  // controlRadius: buttons, pills, segments
    float ball_rim_width = 0;  // ballRimWidth: the hairline around the ball
    constexpr bool operator==(const SkinMetrics&) const = default;
};

struct Skin {
    SkinStyle style = SkinStyle::Smooth;
    SkinPalette dark;
    SkinPalette light;
    SkinMetrics metrics;
    SkinMark mark;  // empty: the BITE mark
    constexpr bool operator==(const Skin&) const = default;
};

// The built-in skins, in the order the Settings window lists them. BITE is the default.
enum class SkinChoice : std::uint8_t { Bite, Pixel };
inline constexpr std::array<SkinChoice, 2> kBuiltinSkins{SkinChoice::Bite, SkinChoice::Pixel};

// The stable id stored in settings.json as "skin".
inline constexpr const char* skin_id(SkinChoice choice) {
    switch (choice) {
        case SkinChoice::Pixel:
            return "pixel";
        case SkinChoice::Bite:
            break;
    }
    return "bite";
}

// A missing, unknown or differently cased id is BITE.
inline constexpr SkinChoice skin_from_id(std::string_view id) {
    return id == "pixel" ? SkinChoice::Pixel : SkinChoice::Bite;
}

// A local skin's id is the name of its folder, <data folder>/skins/<id>/skin.json: 1 to 32 characters
// of a-z, 0-9, '-' and '_'. Lower case only, so that one id names one folder on file systems that
// ignore case; the charset also rules out separators, "." and "..", drive letters, and trailing dots
// and spaces. The Windows device names (con, prn, aux, nul, com0-com9, lpt0-lpt9) are refused too, on
// every platform, so an id means the same folder everywhere. A folder with any other name is skipped.
inline constexpr std::size_t kLocalSkinIdMaxLength = 32;

inline constexpr bool valid_local_skin_id(std::string_view id) {
    if (id.empty() || id.size() > kLocalSkinIdMaxLength) return false;
    for (const char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
    }
    if (id == "con" || id == "prn" || id == "aux" || id == "nul") return false;
    if (id.size() == 4 && (id.substr(0, 3) == "com" || id.substr(0, 3) == "lpt") && id[3] >= '0' && id[3] <= '9')
        return false;
    return true;
}

// The Skin setting ("skin" in settings.json) names a built-in skin by its id ("bite", "pixel") or a
// local skin as "local:<id>". Built-in ids are reserved: a local folder named "pixel" is still only
// "local:pixel".
inline constexpr std::string_view kLocalSkinPrefix = "local:";

// The id of a local skin setting, or empty when the setting is not "local:" and a valid id.
inline constexpr std::string_view local_skin_id(std::string_view setting) {
    if (setting.substr(0, kLocalSkinPrefix.size()) != kLocalSkinPrefix) return {};
    const auto id = setting.substr(kLocalSkinPrefix.size());
    return valid_local_skin_id(id) ? id : std::string_view{};
}

inline std::string local_skin_setting(std::string_view id) { return std::string(kLocalSkinPrefix) + std::string(id); }

// "bite", "pixel" and "local:<valid id>" stay as they are; anything else, a missing value included,
// becomes "bite".
inline std::string normalize_skin_setting(std::string_view setting) {
    if (!local_skin_id(setting).empty()) return std::string(setting);
    return skin_id(skin_from_id(setting));
}

// The built-in skin: BITE, a quiet near-neutral palette with one burnt orange accent, in a dark and
// a light version. The UI picks the version that matches the Windows app mode.
inline constexpr Skin builtin_skin() {
    Skin skin;
    auto& dark = skin.dark;
    dark.set(SkinRole::Surface, 0x191B1D);
    dark.set(SkinRole::SurfaceRaised, 0x24272A);
    dark.set(SkinRole::Border, 0x42464A);
    dark.set(SkinRole::Ink, 0xF4F4F2);
    dark.set(SkinRole::InkMuted, 0xA8A8A8);
    dark.set(SkinRole::Accent, 0xF09662);
    dark.set(SkinRole::Focus, 0xF4F4F2);
    dark.set(SkinRole::ChartBar, 0x5A5E63);
    dark.set(SkinRole::Success, 0x70C59A);
    dark.set(SkinRole::Warning, 0xEDBD65);
    dark.set(SkinRole::Error, 0xFF938C);
    dark.set(SkinRole::SourceClaude, 0xDB9875);
    dark.set(SkinRole::SourceCodex, 0x5AE6C6);
    dark.set(SkinRole::SourceGrok, 0x8B85DE);
    dark.set(SkinRole::SourcePi, 0x5DB2CC);
    dark.set(SkinRole::SourceDsh, 0xC96FA4);
    dark.set(SkinRole::SourceAntigravity, 0x909B2F);
    dark.set(SkinRole::SourceGemini, 0xB6AAFF);
    dark.set(SkinRole::SourceCopilot, 0xD0D267);
    dark.set(SkinRole::SourceHermes, 0x53A48A);
    dark.set(SkinRole::SourceQwen, 0xACD9A2);
    dark.set(SkinRole::SourceKimi, 0x78D9FE);
    dark.set(SkinRole::SourceAmp, 0xA781B8);
    dark.set(SkinRole::SourceDroid, 0xC37C76);
    dark.set(SkinRole::SourceCodebuff, 0xC88FBB);
    dark.set(SkinRole::SourceCline, 0x76CF8A);
    dark.set(SkinRole::SourceGoose, 0xB5C159);
    dark.set(SkinRole::SourceOpenCode, 0x6BCAC9);
    dark.set(SkinRole::SourceKilo, 0x7CA2F6);
    dark.set(SkinRole::SourceZCode, 0xE89FB5);
    dark.set(SkinRole::SourceOpenClaw, 0xB8A636);
    dark.set(SkinRole::SourceOmp, 0x7293CA);
    dark.set(SkinRole::SourceDevin, 0xE680A1);
    dark.set(SkinRole::SourceMux, 0x57BC80);
    dark.set(SkinRole::SourceZed, 0xE19AE5);
    dark.set(SkinRole::SourceForge, 0xB88FE6);
    dark.set(SkinRole::SourceMistralVibe, 0xFDADE2);
    dark.set(SkinRole::SourceMiniMax, 0xDE4E5A);
    dark.set(SkinRole::BallRim, 0x42464A);
    auto& light = skin.light;
    light.set(SkinRole::Surface, 0xF8F8F7);
    light.set(SkinRole::SurfaceRaised, 0xFFFFFF);
    light.set(SkinRole::Border, 0xD1D3D4);
    light.set(SkinRole::Ink, 0x202224);
    light.set(SkinRole::InkMuted, 0x545454);
    light.set(SkinRole::Accent, 0x974419);
    light.set(SkinRole::Focus, 0x202224);
    light.set(SkinRole::ChartBar, 0xBFC3C7);
    light.set(SkinRole::Success, 0x236644);
    light.set(SkinRole::Warning, 0x805500);
    light.set(SkinRole::Error, 0xA32F31);
    light.set(SkinRole::SourceClaude, 0xA45431);
    light.set(SkinRole::SourceCodex, 0x00997F);
    light.set(SkinRole::SourceGrok, 0x7C76CD);
    light.set(SkinRole::SourcePi, 0x046F87);
    light.set(SkinRole::SourceDsh, 0x812E63);
    light.set(SkinRole::SourceAntigravity, 0x818C19);
    light.set(SkinRole::SourceGemini, 0x534294);
    light.set(SkinRole::SourceCopilot, 0x565602);
    light.set(SkinRole::SourceHermes, 0x06614B);
    light.set(SkinRole::SourceQwen, 0x66915C);
    light.set(SkinRole::SourceKimi, 0x0391B7);
    light.set(SkinRole::SourceAmp, 0x654274);
    light.set(SkinRole::SourceDroid, 0x7D3D39);
    light.set(SkinRole::SourceCodebuff, 0x834F78);
    light.set(SkinRole::SourceCline, 0x2D8949);
    light.set(SkinRole::SourceGoose, 0x626A09);
    light.set(SkinRole::SourceOpenCode, 0x198585);
    light.set(SkinRole::SourceKilo, 0x3E5FAD);
    light.set(SkinRole::SourceZCode, 0x9F5D72);
    light.set(SkinRole::SourceOpenClaw, 0x857505);
    light.set(SkinRole::SourceOmp, 0x345284);
    light.set(SkinRole::SourceDevin, 0x9C3E60);
    light.set(SkinRole::SourceMux, 0x0B7643);
    light.set(SkinRole::SourceZed, 0x9A579E);
    light.set(SkinRole::SourceForge, 0x754D9E);
    light.set(SkinRole::SourceMistralVibe, 0xB5619B);
    light.set(SkinRole::SourceMiniMax, 0x720024);
    // Darker than Border: the ball sits on the desktop, often white or light grey, not on the surface.
    light.set(SkinRole::BallRim, 0x8A8D90);
    skin.metrics = {8, 4, 1};
    return skin;
}

// Pixel: a warm paper-and-ink palette with square corners, a heavier rim and an 8x8 bitten-dot mark.
// The ball and the card draw it from square cells on whole device pixels (SkinStyle::Pixel).
inline constexpr Skin pixel_skin() {
    Skin skin;
    skin.style = SkinStyle::Pixel;
    skin.mark = skin_mark_from_rows(
                    "..###...\n"
                    ".####...\n"
                    "#####..#\n"
                    "########\n"
                    "########\n"
                    "########\n"
                    ".######.\n"
                    "..####..")
                    .value_or(SkinMark{});
    auto& dark = skin.dark;
    dark.set(SkinRole::Surface, 0x1B1D22);
    dark.set(SkinRole::SurfaceRaised, 0x262932);
    dark.set(SkinRole::Border, 0x4A4F5C);
    dark.set(SkinRole::Ink, 0xF2EFE6);
    dark.set(SkinRole::InkMuted, 0xA9A79F);
    dark.set(SkinRole::Accent, 0xFF9B54);
    dark.set(SkinRole::Focus, 0xF2EFE6);
    dark.set(SkinRole::ChartBar, 0x5B606D);
    dark.set(SkinRole::Success, 0x70C59A);
    dark.set(SkinRole::Warning, 0xEDBD65);
    dark.set(SkinRole::Error, 0xFF938C);
    dark.set(SkinRole::SourceClaude, 0xDB9875);
    dark.set(SkinRole::SourceCodex, 0x5AE6C6);
    dark.set(SkinRole::SourceGrok, 0x8B85DE);
    dark.set(SkinRole::SourcePi, 0x5DB2CC);
    dark.set(SkinRole::SourceDsh, 0xC96FA4);
    dark.set(SkinRole::SourceAntigravity, 0x909B2F);
    dark.set(SkinRole::SourceGemini, 0xB6AAFF);
    dark.set(SkinRole::SourceCopilot, 0xD0D267);
    dark.set(SkinRole::SourceHermes, 0x53A48A);
    dark.set(SkinRole::SourceQwen, 0xACD9A2);
    dark.set(SkinRole::SourceKimi, 0x78D9FE);
    dark.set(SkinRole::SourceAmp, 0xA781B8);
    dark.set(SkinRole::SourceDroid, 0xC37C76);
    dark.set(SkinRole::SourceCodebuff, 0xC88FBB);
    dark.set(SkinRole::SourceCline, 0x76CF8A);
    dark.set(SkinRole::SourceGoose, 0xB5C159);
    dark.set(SkinRole::SourceOpenCode, 0x6BCAC9);
    dark.set(SkinRole::SourceKilo, 0x7CA2F6);
    dark.set(SkinRole::SourceZCode, 0xE89FB5);
    dark.set(SkinRole::SourceOpenClaw, 0xB8A636);
    dark.set(SkinRole::SourceOmp, 0x7293CA);
    dark.set(SkinRole::SourceDevin, 0xE680A1);
    dark.set(SkinRole::SourceMux, 0x57BC80);
    dark.set(SkinRole::SourceZed, 0xE19AE5);
    dark.set(SkinRole::SourceForge, 0xB88FE6);
    dark.set(SkinRole::SourceMistralVibe, 0xFDADE2);
    dark.set(SkinRole::SourceMiniMax, 0xDE4E5A);
    // Lighter than Border: a rim in the border colour vanished on grey desktops.
    dark.set(SkinRole::BallRim, 0x9AA0AE);
    auto& light = skin.light;
    light.set(SkinRole::Surface, 0xF3EFE3);
    light.set(SkinRole::SurfaceRaised, 0xFFFDF6);
    light.set(SkinRole::Border, 0xC9C2AE);
    light.set(SkinRole::Ink, 0x23221E);
    light.set(SkinRole::InkMuted, 0x5A574E);
    light.set(SkinRole::Accent, 0x9A4212);
    light.set(SkinRole::Focus, 0x23221E);
    light.set(SkinRole::ChartBar, 0xBDB6A2);
    light.set(SkinRole::Success, 0x236644);
    light.set(SkinRole::Warning, 0x805500);
    light.set(SkinRole::Error, 0xA32F31);
    light.set(SkinRole::SourceClaude, 0xA45431);
    light.set(SkinRole::SourceCodex, 0x00997F);
    light.set(SkinRole::SourceGrok, 0x7C76CD);
    light.set(SkinRole::SourcePi, 0x046F87);
    light.set(SkinRole::SourceDsh, 0x812E63);
    light.set(SkinRole::SourceAntigravity, 0x818C19);
    light.set(SkinRole::SourceGemini, 0x534294);
    light.set(SkinRole::SourceCopilot, 0x565602);
    light.set(SkinRole::SourceHermes, 0x06614B);
    light.set(SkinRole::SourceQwen, 0x66915C);
    light.set(SkinRole::SourceKimi, 0x0391B7);
    light.set(SkinRole::SourceAmp, 0x654274);
    light.set(SkinRole::SourceDroid, 0x7D3D39);
    light.set(SkinRole::SourceCodebuff, 0x834F78);
    light.set(SkinRole::SourceCline, 0x2D8949);
    light.set(SkinRole::SourceGoose, 0x626A09);
    light.set(SkinRole::SourceOpenCode, 0x198585);
    light.set(SkinRole::SourceKilo, 0x3E5FAD);
    light.set(SkinRole::SourceZCode, 0x9F5D72);
    light.set(SkinRole::SourceOpenClaw, 0x857505);
    light.set(SkinRole::SourceOmp, 0x345284);
    light.set(SkinRole::SourceDevin, 0x9C3E60);
    light.set(SkinRole::SourceMux, 0x0B7643);
    light.set(SkinRole::SourceZed, 0x9A579E);
    light.set(SkinRole::SourceForge, 0x754D9E);
    light.set(SkinRole::SourceMistralVibe, 0xB5619B);
    light.set(SkinRole::SourceMiniMax, 0x720024);
    light.set(SkinRole::BallRim, 0x8C8778);
    skin.metrics = {2, 0, 2};
    return skin;
}

inline constexpr Skin builtin_skin(SkinChoice choice) {
    return choice == SkinChoice::Pixel ? pixel_skin() : builtin_skin();
}

// WCAG 2 contrast ratio of two opaque 0xRRGGBB colours, from 1 (same) to 21 (black on white).
inline double contrast_ratio(std::uint32_t a, std::uint32_t b) {
    const auto luminance = [](std::uint32_t rgb) {
        const auto channel = [](std::uint32_t value) {
            const double c = static_cast<double>(value & 0xFF) / 255.0;
            return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * channel(rgb >> 16) + 0.7152 * channel(rgb >> 8) + 0.0722 * channel(rgb);
    };
    const double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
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
        case SkinRole::BallRim:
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
        // Every source takes the highlight colour, like the daily chart's bars; the row labels say
        // which source a dot or a share bar segment is.
        case SkinRole::SourceClaude:
        case SkinRole::SourceCodex:
        case SkinRole::SourceGrok:
        case SkinRole::SourcePi:
        case SkinRole::SourceDsh:
        case SkinRole::SourceAntigravity:
        case SkinRole::SourceGemini:
        case SkinRole::SourceCopilot:
        case SkinRole::SourceHermes:
        case SkinRole::SourceQwen:
        case SkinRole::SourceKimi:
        case SkinRole::SourceAmp:
        case SkinRole::SourceDroid:
        case SkinRole::SourceCodebuff:
        case SkinRole::SourceCline:
        case SkinRole::SourceGoose:
        case SkinRole::SourceOpenCode:
        case SkinRole::SourceKilo:
        case SkinRole::SourceZCode:
        case SkinRole::SourceOpenClaw:
        case SkinRole::SourceOmp:
        case SkinRole::SourceDevin:
        case SkinRole::SourceMux:
        case SkinRole::SourceZed:
        case SkinRole::SourceForge:
        case SkinRole::SourceMistralVibe:
        case SkinRole::SourceMiniMax:
            return H::Highlight;
        default:
            return H::None;
    }
}
}  // namespace burndot
