#pragma once

// The pixel style's built-in glyph sets. Pure data, no Win32 types, so the painters and the tests share
// them. A glyph is a matrix of square cells; the painter draws each cell as `cell` x `cell` device pixels
// (burndot/pixel_text.hpp picks the set and the cell). Glyphs are set one cell apart.
//
//   Micro   3 x 5 capitals and digits, only the characters of the ball's value: the ball's smallest value.
//   Small   5 x 7 capitals and digits, x-height 5, 2 rows of descender: captions and chips at 100%.
//   Medium  5 x 9 capitals and digits, x-height 6, 2 rows of descender: body text at 100%, next to
//           SimSun's 12 px strike.
//
// Small and Medium cover printable ASCII and the symbols the card prints (≈ → · … – — × “ ” ‘ ’). Other
// characters (Chinese and everything else) are not in these sets; see burndot/pixel_text.hpp.

#include <array>
#include <cstdint>
#include <span>

namespace burndot {

enum class PixelFontId : std::uint8_t { Micro, Small, Medium };

inline constexpr int kPixelFontMaxRows = 11;
inline constexpr int kPixelGlyphMaxWidth = 8;
inline constexpr int kPixelGlyphGap = 1;  // cells between two glyphs

struct PixelGlyph {
    char32_t ch = 0;
    int width = 0;  // cells, 1 to kPixelGlyphMaxWidth
    // One row per cell row from the top of the font's box. Bit (width - 1 - x) is the cell in column x,
    // so a row reads left to right as it is written in binary. Rows below the font's height are 0.
    std::array<std::uint16_t, kPixelFontMaxRows> rows{};

    constexpr bool on(int x, int y) const {
        if (x < 0 || x >= width || y < 0 || y >= kPixelFontMaxRows) return false;
        return ((rows[static_cast<std::size_t>(y)] >> (width - 1 - x)) & 1u) != 0;
    }
};

struct PixelFont {
    PixelFontId id = PixelFontId::Small;
    int rows = 0;    // the box's height in cells
    int ascent = 0;  // rows above the baseline; the baseline is the bottom of row ascent - 1
    int cap = 0;     // the height of capitals and digits, standing on the baseline
    int x_height = 0;
    std::span<const PixelGlyph> glyphs;

    int descent() const { return rows - ascent; }
    // The glyph for `ch`, or nullptr when the set has none.
    const PixelGlyph* find(char32_t ch) const;
};

const PixelFont& pixel_font(PixelFontId id);

// Whether cell (x, y) of `glyph` is inked when it is set `bold`: struck twice, the second strike a cell to
// the right, so that a bold glyph is one cell wider.
constexpr bool pixel_ink(const PixelGlyph& glyph, int x, int y, bool bold) {
    return glyph.on(x, y) || (bold && glyph.on(x - 1, y));
}

}  // namespace burndot
