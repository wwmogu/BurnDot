#include "burndot/pixel_icons.hpp"

#include <array>
#include <cmath>

namespace burndot {
namespace {

using Rows7 = std::array<std::string_view, 7>;

// Seven cells square, drawn at the pixel style's 2 DIP cell: about 14 DIPs, the size of the 13 DIP font
// glyphs they replace.

// Refresh: a ring open on the right below a filled arrow head in the top right corner, the arc running
// clockwise over the top into the head.
constexpr Rows7 kRefresh7{
    "..###.#",  //
    ".#...##",  //
    "#...###",  //
    "#......",  //
    "#.....#",  //
    ".#...#.",  //
    "..###..",  //
};

// Settings: a ring with eight square teeth around a centre hole.
constexpr Rows7 kSettings7{
    "..#.#..",  //
    ".#####.",  //
    "##...##",  //
    ".#...#.",  //
    "##...##",  //
    ".#####.",  //
    "..#.#..",  //
};

// Close: the two diagonals, one cell wide.
constexpr Rows7 kClose7{
    "#.....#",  //
    ".#...#.",  //
    "..#.#..",  //
    "...#...",  //
    "..#.#..",  //
    ".#...#.",  //
    "#.....#",  //
};

// Warning: a filled triangle with the exclamation mark cut out of it, its stem and dot on the middle
// column.
constexpr Rows7 kWarning7{
    "...#...",  //
    "..###..",  //
    "..#.#..",  //
    ".##.##.",  //
    ".#####.",  //
    "###.###",  //
    "#######",  //
};

constexpr std::array<PixelIconMask, 1> kRefresh{{{PixelIcon::Refresh, 7, kRefresh7}}};
constexpr std::array<PixelIconMask, 1> kSettings{{{PixelIcon::Settings, 7, kSettings7}}};
constexpr std::array<PixelIconMask, 1> kClose{{{PixelIcon::Close, 7, kClose7}}};
constexpr std::array<PixelIconMask, 1> kWarning{{{PixelIcon::Warning, 7, kWarning7}}};

}  // namespace

std::span<const PixelIconMask> pixel_icon_masks(PixelIcon icon) {
    switch (icon) {
        case PixelIcon::Refresh:
            return kRefresh;
        case PixelIcon::Settings:
            return kSettings;
        case PixelIcon::Close:
            return kClose;
        case PixelIcon::Warning:
            return kWarning;
    }
    return {};
}

PixelIconFit fit_pixel_icon(PixelIcon icon, int cell, double glyph_px) {
    PixelIconFit best;
    if (cell < 1) cell = 1;
    for (const auto& mask : pixel_icon_masks(icon)) {
        const int px = mask.size * cell;
        // The masks come smallest first, so a tie (<=) goes to the larger.
        if (!best.mask || std::abs(px - glyph_px) <= std::abs(best.px - glyph_px)) best = {&mask, cell, px};
    }
    return best;
}

}  // namespace burndot
