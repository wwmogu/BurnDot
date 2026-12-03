#pragma once

// How the pixel style sets text: which glyph set and cell each text role uses at a display scale, which
// size of the system's dot-matrix Chinese font goes beside it, and how a line is laid out from built-in
// glyphs and Chinese runs. Pure arithmetic, no Win32 types. The window layer measures and draws a line
// only through layout_pixel_line, so what it lays out is what it paints; the Chinese runs are measured
// and rasterised by the window layer and passed in as a callback.
//
// The style changes how text looks, never what it says: a string with a character that neither the
// built-in sets nor the Chinese font can draw has no pixel layout, and the painter draws the whole string
// with the smooth text path instead.

#include "burndot/pixel_font.hpp"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

// The card's and ball's text roles, after the smooth text formats (ui/text_formats.hpp).
enum class PixelTextRole : std::uint8_t {
    Hero,    // 29 DIP semibold: the period's total
    Title,   // 15 DIP semibold: the card's name
    Body,    // 13 DIP: rows, period names, notices, buttons
    Strong,  // 13 DIP semibold: the selected period
    Detail,  // 11 DIP: captions, the updated line, the footer
    Tag,     // 10 DIP: chips, model lines, the ball's caption
};

// The role of a smooth text format: the role whose size is nearest `size_dip`, semibold or not.
PixelTextRole pixel_text_role(float size_dip, bool semibold);

// The smooth format's size in DIPs and whether it is semibold.
float pixel_role_size(PixelTextRole role);
bool pixel_role_bold(PixelTextRole role);

// Cap height of the smooth font (Segoe UI) as a share of its size.
inline constexpr float kSmoothCapHeight = 0.7f;
// The Chinese font's size in pixels per pixel of Latin cap height beside it: SimSun's 12 px strike next
// to 9 px capitals.
inline constexpr int kCjkPerCapNum = 4, kCjkPerCapDen = 3;

struct PixelTextStyle {
    PixelFontId font = PixelFontId::Small;
    int cell = 1;       // device pixels per glyph cell
    bool bold = false;  // each glyph struck twice, one device pixel apart (only at 1 px cells)
    int cjk_ppem = 0;   // the Chinese strike's size in its own pixels; 0: no strike, no Chinese
    int cjk_scale = 1;  // device pixels per strike pixel
    bool cjk_bold = false;

    int cap_px() const;  // capital height in device pixels
};

// The style of `role` at `scale` device pixels per DIP.
//
// Latin: the glyph set (Small, 7 cells; Medium, 9) and the whole-pixel cell whose capital height is the
// largest not above 105% of the smooth font's (size x kSmoothCapHeight x scale), unless that is under 75% of
// it, then the next larger; text never grows much past the layout the card was designed for. Bold (a
// semibold role) strikes each glyph twice where the cell is 1 px; at larger cells the strokes are already
// two pixels or more.
//
// Chinese: the strike from `strikes` (the sizes in pixels with hand-made bitmaps, ascending; SimSun has 12 to
// 17), times a whole number, whose size is nearest kCjkPerCap times the Latin capital height (a tie takes the
// smaller). In a Chinese interface (`cjk_context`) the Latin capitals are at least 3/4 of the smallest strike,
// so that digits beside Chinese are not dwarfed by it.
PixelTextStyle pixel_text_style(PixelTextRole role, float scale, bool cjk_context, std::span<const int> strikes);

// Characters drawn from the Chinese strike: CJK ideographs, kana, CJK symbols and punctuation, and full-width
// forms. Everything else must be in the built-in set.
bool pixel_cjk_char(char32_t ch);

// One piece of a laid out line: a built-in glyph, or a run of Chinese characters for the strike.
struct PixelPiece {
    const PixelGlyph* glyph = nullptr;
    std::u32string cjk;
    int x = 0;      // device pixels from the line's left edge
    int width = 0;  // device pixels: the glyph's cells (and the bold stroke), or the run's advance
};

struct PixelLine {
    bool ok = false;  // false: draw the string with the smooth text path
    int width = 0;    // device pixels from the first piece's left to the last piece's right
    std::vector<PixelPiece> pieces;
};

// The advance of a Chinese run in the strike's own pixels, or a negative number when the font cannot draw
// every character of it.
using CjkAdvance = std::function<int(std::u32string_view run)>;

// Lays out `text` in `style`: built-in glyphs a cell apart, Chinese runs at their advance times
// style.cjk_scale. Not ok when the text has a character that is neither in the style's set nor a Chinese
// character the strike can draw (or no strike), or a code point that is not a character.
PixelLine layout_pixel_line(std::u32string_view text, const PixelTextStyle& style, const CjkAdvance& cjk_advance);

// The ball's value: the largest built-in setting that fits a box `box_width` x `box_height` device
// pixels. Candidates are Small and Micro at cells from `max_cell` down to 1, largest capitals first, where
// Small's count a quarter more (5 x 7 glyphs at 2 px read better than 3 x 5 ones at 3 px); one needs capitals
// of at least `min_cap_px`, except Small at a 1 px cell (its glyphs as drawn), the last choice when nothing
// larger fits. The line is centred: `left` and `top` place the font box's top-left corner inside the box.
// Not ok when nothing fits.
struct PixelValueFit {
    bool ok = false;
    PixelTextStyle style;
    PixelLine line;
    int left = 0;
    int top = 0;
};
PixelValueFit fit_pixel_value(std::u32string_view text, int box_width, int box_height, int max_cell, int min_cap_px);

}  // namespace burndot
