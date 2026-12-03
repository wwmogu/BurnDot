#pragma once
#include "panel_window.hpp"
#include "source_row.hpp"
#include "brush_cache.hpp"
#include "burndot/report.hpp"
#include "burndot/settings.hpp"
namespace ui {
struct CardScene {
    const burndot::PanelModel& model;
    const burndot::PanelLayout& layout;
    const std::vector<burndot::DayPoint>& days;
    const burndot::Settings& settings;
    burndot::PanelPeriod period;
    std::wstring age;
    int row_scroll;
    bool loading, failed;
};
struct CardFonts {
    RowFonts row;
    IDWriteTextFormat* title;
    IDWriteTextFormat* hero;
    IDWriteTextFormat* strong;  // the selected period
    IDWriteTextFormat* icon;    // Segoe MDL2 Assets glyphs
};
void paint_card(ID2D1RenderTarget&, IDWriteFactory*, PanelWindow&, BrushCache&, const CardScene&, CardFonts);
}  // namespace ui
