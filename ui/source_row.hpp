#pragma once
#include "draw.hpp"
#include "burndot/panel_model.hpp"
namespace ui {
struct RowFonts {
    IDWriteTextFormat* body;
    IDWriteTextFormat* detail;
    IDWriteTextFormat* tag;
};
enum class Chevron { Right, Down, Up };
// A small open chevron centred on (x, y), drawn as two strokes so it needs no font.
void paint_chevron(Canvas&, float x, float y, Chevron, Role);
// The left edge, in DIPs on whole device pixels, of the pixel style's chevron at (x, y).
float pixel_chevron_left(Canvas&, float x, float y, Chevron);
// The air between text and a chevron or a chip's edge in the pixel style: two cells (4 DIPs at 100%). Pixel
// text has no side bearings, so it needs more than the smooth font's 3 DIPs to look as far away.
float pixel_text_air(Canvas&);
// A quiet label chip (hairline border) with its text, 16 DIP tall, from `x` centred on `mid_y`, as wide as the
// text measures (Canvas::measure) and 10 DIPs. Returns its width, or 0 when it would pass `limit` and was not
// drawn.
float paint_chip(Canvas&, IDWriteFactory*, IDWriteTextFormat*, std::wstring_view, float x, float mid_y, float limit,
                 Role border, Role ink);
// One source row. `share_total` is the period's total tokens; 0 leaves the percent column empty.
void paint_row(Canvas&, IDWriteFactory*, RowFonts, const burndot::PanelModelRow&, D2D1_RECT_F, int base_height,
               bool expanded, std::int64_t share_total, std::string_view language);
}  // namespace ui
