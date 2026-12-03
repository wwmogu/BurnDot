#pragma once

// Card geometry in DIPs. (0, 0) is the card's top left, not the shadow.
// The window adds a 14 DIP shadow around this card.

#include "burndot/panel_model.hpp"

#include <vector>

namespace burndot {

enum class CompactLevel { Full, NoChart, ShortRows, ScrollRows };

enum class PanelHit : int {
    Refresh = 2,
    Settings = 3,
    Close = 4,
    RangeToday = 10,
    RangeWeek = 11,
    RangeMonth = 12,
    RangeMore = 16,
    ModeAuto = 17,
    ModeTable = 18,
    ModeLogged = 19,
    RowBase = 20,
    Details = 30,
    NoticeBase = 31,
    ShowFolders = 33,
    BarBase = 40
};

struct DipRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    int right() const { return x + w; }
    int bottom() const { return y + h; }
    bool overlaps(const DipRect& other) const {
        return x < other.right() && right() > other.x && y < other.bottom() && bottom() > other.y;
    }
    bool inside(int width, int height) const {
        return w >= 0 && h >= 0 && x >= 0 && y >= 0 && right() <= width && bottom() <= height;
    }
};

struct PanelBox {
    int id = 0;
    DipRect rect;
};

struct PanelLayout {
    int width = 400;
    int height = 0;
    CompactLevel compact = CompactLevel::Full;
    int expanded_row = -1;
    bool scroll_rows = false;
    DipRect row_viewport;
    int row_content_height = 0;
    DipRect chart;
    // The "no usage in this period" line under the totals; empty unless the model shows it.
    DipRect no_usage;
    bool show_chart = true;
    int row_height = 44;
    int row_extra = 64;
    std::vector<DipRect> rows;
    std::vector<PanelBox> focus;
    std::vector<PanelBox> bars;
};

// avail_h is the card height that fits in the work area. expanded_row is -1 or 0..4.
inline PanelLayout layout_panel(const PanelModel& model, int expanded_row, int avail_h) {
    const int pad = 16;
    const int inner_w = 400 - pad * 2;
    const int left = pad;
    auto place = [&](PanelLayout& layout, CompactLevel level) {
        layout = PanelLayout{};
        layout.compact = level;
        layout.expanded_row = expanded_row;
        layout.show_chart = level == CompactLevel::Full;
        layout.row_height = level == CompactLevel::ShortRows || level == CompactLevel::ScrollRows ? 36 : 44;
        layout.scroll_rows = level == CompactLevel::ScrollRows;
        const int row_count = static_cast<int>(model.rows.size());
        int y = pad;
        auto push = [&](int id, int x, int yy, int w, int h) {
            layout.focus.push_back(PanelBox{id, DipRect{x, yy, w, h}});
        };
        push(static_cast<int>(PanelHit::Refresh), left + inner_w - 28 * 3 - 8, y + 10, 28, 28);
        push(static_cast<int>(PanelHit::Settings), left + inner_w - 28 * 2 - 4, y + 10, 28, 28);
        push(static_cast<int>(PanelHit::Close), left + inner_w - 28, y + 10, 28, 28);
        y += 48;
        const int pill_w = (inner_w - 12) / 4;
        const int pills[] = {static_cast<int>(PanelHit::RangeToday), static_cast<int>(PanelHit::RangeWeek),
                             static_cast<int>(PanelHit::RangeMonth), static_cast<int>(PanelHit::RangeMore)};
        for (int i = 0; i < 4; ++i) push(pills[i], left + i * (pill_w + 4), y, pill_w, 28);
        y += 28 + 8;
        const int seg_w = (inner_w - 8) / 3;
        push(static_cast<int>(PanelHit::ModeAuto), left, y, seg_w, 26);
        push(static_cast<int>(PanelHit::ModeTable), left + seg_w + 4, y, seg_w, 26);
        push(static_cast<int>(PanelHit::ModeLogged), left + (seg_w + 4) * 2, y, inner_w - (seg_w + 4) * 2, 26);
        y += 26 + 10;
        y += 56;
        if (model.show_no_usage) {
            layout.no_usage = DipRect{left, y - 2, inner_w, 16};
            y += 18;
        }
        y += 8;
        const int rows_top = y;
        int content = 0;
        layout.rows.clear();
        for (int i = 0; i < row_count; ++i) {
            int h = layout.row_height;
            if (i == expanded_row) h += layout.row_extra;
            layout.rows.push_back(DipRect{left, content, inner_w, h});
            content += h;
        }
        if (model.no_logs_anywhere) {
            layout.rows.clear();
            content = 0;
            push(static_cast<int>(PanelHit::ShowFolders), left, y, 180, 28);
            y += 36;
        } else if (layout.scroll_rows) {
            const int footer_block = 56 + pad + (layout.show_chart ? 88 : 0) + 8;
            int view_h = avail_h - rows_top - footer_block;
            if (view_h < layout.row_height) view_h = layout.row_height;
            layout.row_viewport = DipRect{left, rows_top, inner_w, view_h};
            layout.row_content_height = content;
            y += view_h;
        } else {
            layout.row_viewport = DipRect{left, rows_top, inner_w, content};
            layout.row_content_height = content;
            for (int i = 0; i < row_count; ++i) {
                DipRect rect = layout.rows[static_cast<std::size_t>(i)];
                rect.y += rows_top;
                layout.rows[static_cast<std::size_t>(i)] = rect;
                layout.focus.push_back(PanelBox{static_cast<int>(PanelHit::RowBase) + i, rect});
            }
            y += content;
        }
        y += 8;
        if (layout.show_chart) {
            layout.chart = DipRect{left, y, inner_w, 80};
            const int bars = model.rows.empty() ? 0 : 14;
            if (bars > 0) {
                const int slot = inner_w / bars;
                for (int i = 0; i < bars; ++i) {
                    layout.bars.push_back(PanelBox{static_cast<int>(PanelHit::BarBase) + i,
                                                   DipRect{left + i * slot, y + 16, std::max(slot - 2, 1), 64}});
                }
            }
            y += 88;
        }
        const int notice_count = std::min(static_cast<int>(model.notices.size()), 2);
        for (int i = 0; i < notice_count; ++i) {
            push(static_cast<int>(PanelHit::NoticeBase) + i, left, y, inner_w, 16);
            y += 16;
        }
        const int footer_top = y;
        push(static_cast<int>(PanelHit::Details), left, footer_top + 28, 88, 26);
        y = footer_top + 56;
        y += pad;
        layout.height = y;
    };

    PanelLayout full;
    place(full, CompactLevel::Full);
    if (avail_h >= full.height) return full;
    PanelLayout no_chart;
    place(no_chart, CompactLevel::NoChart);
    if (avail_h >= no_chart.height) return no_chart;
    PanelLayout short_rows;
    place(short_rows, CompactLevel::ShortRows);
    if (avail_h >= short_rows.height) return short_rows;
    PanelLayout scrolling;
    place(scrolling, CompactLevel::ScrollRows);
    if (scrolling.height > avail_h) scrolling.height = std::max(avail_h, 200);
    return scrolling;
}

}  // namespace burndot
