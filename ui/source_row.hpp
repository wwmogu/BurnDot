#pragma once
#include "draw.hpp"
#include "burndot/panel_model.hpp"
namespace ui {
struct RowFonts {
    IDWriteTextFormat* body;
    IDWriteTextFormat* detail;
    IDWriteTextFormat* tag;
};
void paint_row(Canvas&, IDWriteFactory*, RowFonts, const burndot::PanelModelRow&, D2D1_RECT_F, int base_height,
               bool expanded, std::int64_t peak, std::string_view language);
}  // namespace ui
