#pragma once

// The pixel style's icons: the card's refresh, settings and close buttons and the notices' warning
// sign, drawn from square cells where the smooth style draws Segoe MDL2 Assets glyphs. Pure data and
// arithmetic, no Win32 types; the painters scale a cell to whole device pixels.

#include <cstddef>
#include <span>
#include <string_view>

namespace burndot {

enum class PixelIcon { Refresh, Settings, Close, Warning };

// One drawing of an icon in a `size` x `size` cell grid. Each row is `size` characters, top row first:
// '#' is a cell that is on, '.' one that is off.
struct PixelIconMask {
    PixelIcon icon = PixelIcon::Refresh;
    int size = 0;
    std::span<const std::string_view> rows;

    constexpr bool on(int x, int y) const {
        if (x < 0 || y < 0 || x >= size || y >= size) return false;
        return rows[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] == '#';
    }
};

// The icon's drawings, smallest first: 11 cells (for cells of 2 pixels and more) and 13 cells (one
// cell a pixel at 100%, where the font glyph is about 13 pixels).
std::span<const PixelIconMask> pixel_icon_masks(PixelIcon icon);

struct PixelIconFit {
    const PixelIconMask* mask = nullptr;
    int cell = 0;  // device pixels per cell
    int px = 0;    // device pixels across: mask->size * cell
};

// The drawing of `icon` to use where the smooth style draws a font glyph about `glyph_px` device pixels
// across, at the pixel style's cell of `cell` device pixels (1 DIP in whole pixels, at least 1): of the
// icon's drawings at that cell, the one nearest glyph_px across, a tie going to the larger.
PixelIconFit fit_pixel_icon(PixelIcon icon, int cell, double glyph_px);

}  // namespace burndot
