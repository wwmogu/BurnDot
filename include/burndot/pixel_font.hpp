#pragma once

// The pixel style's built-in glyph set and its layout. Pure data and arithmetic, no Win32 types, so
// the ball painter and the tests share it. Every glyph is drawn from square cells on a matrix seven
// cells tall and at most five wide; glyphs are set one cell apart. Only the characters the ball's big
// value can contain have a glyph. A string with any other character has no pixel layout, and the
// painter draws it in the system font instead.

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace burndot {

inline constexpr int kPixelGlyphHeight = 7;  // cells
inline constexpr int kPixelGlyphMaxWidth = 5;
inline constexpr int kPixelGlyphGap = 1;  // cells between two glyphs

struct PixelGlyph {
    char32_t ch = 0;
    int width = 0;  // cells, 1 to kPixelGlyphMaxWidth
    // One row per cell row, top first. Bit (width - 1 - x) is the cell in column x, so a row reads
    // left to right as it is written in binary.
    std::array<std::uint8_t, kPixelGlyphHeight> rows{};

    constexpr bool on(int x, int y) const {
        if (x < 0 || x >= width || y < 0 || y >= kPixelGlyphHeight) return false;
        return ((rows[static_cast<std::size_t>(y)] >> (width - 1 - x)) & 1u) != 0;
    }
};

// Every glyph, in a fixed order.
std::span<const PixelGlyph> pixel_glyphs();

// The glyph for `ch`, or nullptr when the set has none.
const PixelGlyph* find_pixel_glyph(char32_t ch);

// One glyph of a laid out string: its top-left corner in device pixels inside the layout's box.
struct PixelGlyphPlacement {
    const PixelGlyph* glyph = nullptr;
    int x = 0;
    int y = 0;
};

struct PixelTextLayout {
    bool fits = false;  // false: draw the string in the system font instead
    int cell = 0;       // device pixels per cell
    int width = 0;      // device pixels the glyphs cover
    int height = 0;
    std::vector<PixelGlyphPlacement> glyphs;
};

// The width of `text` (UTF-8) in cells, glyph gaps included, or -1 when it is empty, is not valid
// UTF-8, or has a character without a glyph.
int pixel_text_cells(std::string_view text);

// Lays out `text` (UTF-8) in a box `box_width` x `box_height` device pixels. The cell is the largest
// whole number of device pixels, from `preferred_cell` down to 1, at which the whole string fits; the
// glyphs are centred in the box (an odd pixel left over goes right and below). `fits` is false, with
// no glyphs, when the string has no pixel layout (see pixel_text_cells) or does not fit even at 1 px.
PixelTextLayout layout_pixel_text(std::string_view text, int box_width, int box_height, int preferred_cell);

}  // namespace burndot
