#pragma once

// Card geometry in DIPs. (0, 0) is the card's top left, not the shadow.
// The window adds a 14 DIP shadow around this card.

#include "burndot/panel_model.hpp"
#include "burndot/source.hpp"

#include <algorithm>
#include <initializer_list>
#include <vector>

namespace burndot {

enum class CompactLevel { Full, NoChart, ShortRows, ScrollRows };

enum class PanelHit : int {
    Refresh = 2,
    Settings = 3,
    Close = 4,
    Header = 5,  // the empty part of the header; dragging it moves the ball and the card (not a focus box)
    RangeToday = 10,
    RangeWeek = 11,
    RangeMonth = 12,
    RangeMore = 16,
    RowBase = 20,   // RowBase + the source's index in PanelModel::rows
    Details = 30,
    NoticeBase = 31,
    ShowFolders = 33,
    Inactive = 34,  // the "Inactive (N)" row; shows or hides the inactive sources
    BarBase = 40
};
static_assert(static_cast<int>(PanelHit::RowBase) + kSourceCount <= static_cast<int>(PanelHit::Details),
              "row ids must not reach the next hit id");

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

// Where the columns of a source row end, as offsets from the row's left edge. Numbers are drawn
// right-aligned against their `*_right`; the name may run from `name` to `name_end`.
struct RowColumns {
    int dot = 0;       // left of the 8 DIP colour dot
    int name = 16;     // the name starts here
    int name_end = 0;  // the name and its chips stop here
    int share_right = 0;
    int tokens_right = 0;
    int cost_right = 0;
    int chevron = 0;  // left of the 10 DIP chevron box
};

inline RowColumns row_columns(int row_width) {
    RowColumns c;
    c.chevron = row_width - 10;
    c.cost_right = row_width - 22;
    c.tokens_right = row_width - 98;
    c.share_right = row_width - 160;
    c.name_end = row_width - 198;
    return c;
}

// The extra height an expanded row takes: a 14 DIP line for input, output and cache, one per model
// line (at most three, then "+N more"), one for the DeepSeek estimate note, and 8 DIPs of air.
inline int row_expansion_height(const PanelModelRow& row) {
    const int lines =
        1 + static_cast<int>(row.models.size()) + (row.more_models > 0 ? 1 : 0) + (row.cost_line ? 1 : 0);
    return 8 + 14 * lines;
}

struct PanelLayout {
    int width = 400;
    int height = 0;
    CompactLevel compact = CompactLevel::Full;
    int expanded_row = -1;
    bool scroll_rows = false;
    DipRect row_viewport;
    int row_content_height = 0;
    // Header: the mark, the name and the updated time; the icon buttons are focus boxes.
    DipRect header;
    // The period segments (focus boxes) sit in this band; a hairline runs along its bottom.
    DipRect periods;
    // The line of the big total; the cost-mode control is a focus box at its right end.
    DipRect total;
    // Tokens and date range, under the total.
    DipRect subtotal;
    DipRect chart;
    // The "no usage in this period" line under the totals; empty unless the model shows it.
    DipRect no_usage;
    // The token share bar, 8 DIP tall; its label sits in `share_label`. Both empty without tokens.
    DipRect share_label;
    DipRect share;
    // The footer band: the disclaimer at the left, Details (a focus box) at the right.
    DipRect footer;
    bool show_chart = true;
    int row_height = 30;
    int row_extra = 0;  // the expanded row's extra height (row_expansion_height)
    // One rectangle per PanelModel row, in the same coordinates as row_viewport (content
    // coordinates when scroll_rows). A row folded into "Inactive (N)" and not shown has h == 0.
    std::vector<DipRect> rows;
    // The "Inactive (N)" row, in the same coordinates as `rows`; h == 0 when there is none.
    DipRect inactive;
    int inactive_count = 0;
    bool inactive_open = false;
    // Hit ids of the rows and the Inactive row, top to bottom.
    std::vector<int> row_order;
    // Focus boxes in keyboard order (top to bottom). Scrolling rows are not in it.
    std::vector<PanelBox> focus;
    std::vector<PanelBox> bars;
};

// avail_h is the card height that fits in the work area. expanded_row is -1 or an index into
// model.rows. inactive_open lists the inactive sources under the "Inactive (N)" row.
//
// When at least one source has usage, the active sources are listed in source order and every
// inactive one folds into a single "Inactive (N)" row. When none has usage (no usage in the
// period, or a first scan still running) all sources are listed, as before.
//
// fixed_h > 0 makes the card exactly min(fixed_h, avail_h) tall (see stable_card_height).
inline PanelLayout layout_panel(const PanelModel& model, int expanded_row, int avail_h, bool inactive_open = false,
                                int fixed_h = 0) {
    const int pad = 16;
    const int inner_w = 400 - pad * 2;
    const int left = pad;
    const int row_count = static_cast<int>(model.rows.size());
    bool any_active = false;
    std::int64_t share_total = 0;
    for (const auto& row : model.rows) {
        if (row_active(row)) any_active = true;
        if (row.tokens > 0) share_total += row.tokens;
    }
    int inactive_count = 0;
    if (any_active) {
        for (const auto& row : model.rows) inactive_count += row_active(row) ? 0 : 1;
    }

    // rows_block < 0 lays the rows out at full height; otherwise it is the scrolling viewport height.
    // spacer is empty height under the rows, which keeps a short period as tall as a longer one.
    auto place = [&](PanelLayout& layout, CompactLevel level, int rows_block, int spacer) {
        layout = PanelLayout{};
        layout.compact = level;
        layout.expanded_row = expanded_row;
        layout.show_chart = level == CompactLevel::Full;
        layout.row_height = level == CompactLevel::ShortRows || level == CompactLevel::ScrollRows ? 28 : 30;
        layout.scroll_rows = rows_block >= 0;
        layout.inactive_count = inactive_count;
        layout.inactive_open = inactive_open && inactive_count > 0;
        if (expanded_row >= 0 && expanded_row < row_count)
            layout.row_extra = row_expansion_height(model.rows[static_cast<std::size_t>(expanded_row)]);
        auto push = [&](PanelHit id, int x, int yy, int w, int h) {
            layout.focus.push_back(PanelBox{static_cast<int>(id), DipRect{x, yy, w, h}});
        };
        int y = pad;
        layout.header = DipRect{left, y, inner_w, 40};
        push(PanelHit::Refresh, left + inner_w - 28 * 3 - 4, y + 2, 28, 28);
        push(PanelHit::Settings, left + inner_w - 28 * 2 - 2, y + 2, 28, 28);
        push(PanelHit::Close, left + inner_w - 28, y + 2, 28, 28);
        y += 48;

        // Period segments: three fixed slots and More taking the rest (its label can be a longer
        // period name). The slots tile the band, so the whole band is clickable.
        layout.periods = DipRect{left, y, inner_w, 32};
        const int slot[] = {72, 88, 96};
        push(PanelHit::RangeToday, left, y, slot[0], 32);
        push(PanelHit::RangeWeek, left + slot[0], y, slot[1], 32);
        push(PanelHit::RangeMonth, left + slot[0] + slot[1], y, slot[2], 32);
        const int more_x = left + slot[0] + slot[1] + slot[2];
        push(PanelHit::RangeMore, more_x, y, left + inner_w - more_x, 32);
        y += 32 + 12;

        layout.total = DipRect{left, y, inner_w, 40};
        y += 40;
        layout.subtotal = DipRect{left, y, inner_w, 16};
        y += 16;
        if (model.show_no_usage) {
            layout.no_usage = DipRect{left, y + 4, inner_w, 16};
            y += 20;
        }
        if (share_total > 0) {
            y += 14;
            layout.share_label = DipRect{left, y, inner_w, 16};
            y += 22;
            layout.share = DipRect{left, y, inner_w, 8};
            y += 8;
        }
        y += 12;
        const int rows_top = y;

        // Rows and the Inactive row, top to bottom, in content coordinates starting at 0.
        layout.rows.assign(static_cast<std::size_t>(row_count), DipRect{left, 0, inner_w, 0});
        int content = 0;
        auto add_row = [&](int i) {
            int h = layout.row_height;
            if (i == expanded_row) h += layout.row_extra;
            layout.rows[static_cast<std::size_t>(i)] = DipRect{left, content, inner_w, h};
            layout.row_order.push_back(static_cast<int>(PanelHit::RowBase) + i);
            content += h;
        };
        if (!model.no_logs_anywhere) {
            for (int i = 0; i < row_count; ++i) {
                if (!any_active || row_active(model.rows[static_cast<std::size_t>(i)])) add_row(i);
            }
            if (inactive_count > 0) {
                layout.inactive = DipRect{left, content, inner_w, layout.row_height};
                layout.row_order.push_back(static_cast<int>(PanelHit::Inactive));
                content += layout.row_height;
                if (layout.inactive_open) {
                    for (int i = 0; i < row_count; ++i) {
                        if (!row_active(model.rows[static_cast<std::size_t>(i)])) add_row(i);
                    }
                }
            }
        }
        auto row_rect = [&](int id) -> DipRect& {
            if (id == static_cast<int>(PanelHit::Inactive)) return layout.inactive;
            return layout.rows[static_cast<std::size_t>(id - static_cast<int>(PanelHit::RowBase))];
        };

        if (model.no_logs_anywhere) {
            layout.row_order.clear();
            content = 0;
            push(PanelHit::ShowFolders, left, y, 180, 28);
            y += 28;
        } else if (layout.scroll_rows) {
            const int view_h = std::max(rows_block, layout.row_height);
            layout.row_viewport = DipRect{left, rows_top, inner_w, view_h};
            layout.row_content_height = content;
            y += view_h;
        } else {
            layout.row_viewport = DipRect{left, rows_top, inner_w, content};
            layout.row_content_height = content;
            for (const int id : layout.row_order) {
                DipRect& rect = row_rect(id);
                rect.y += rows_top;
                layout.focus.push_back(PanelBox{id, rect});
            }
            y += content;
        }
        y += std::max(spacer, 0);
        y += 14;
        if (layout.show_chart) {
            layout.chart = DipRect{left, y, inner_w, 88};
            const int bars = model.rows.empty() ? 0 : 14;
            for (int i = 0; i < bars; ++i) {
                const int x0 = left + inner_w * i / bars;
                const int x1 = left + inner_w * (i + 1) / bars;
                layout.bars.push_back(
                    PanelBox{static_cast<int>(PanelHit::BarBase) + i, DipRect{x0, y + 24, x1 - x0, 64}});
            }
            y += 88 + 14;
        }
        const int notice_count = std::min(static_cast<int>(model.notices.size()), 2);
        for (int i = 0; i < notice_count; ++i) {
            push(static_cast<PanelHit>(static_cast<int>(PanelHit::NoticeBase) + i), left, y, inner_w, 26);
            y += 26 + (i + 1 < notice_count ? 6 : 0);
        }
        if (notice_count > 0) y += 10;
        layout.footer = DipRect{left, y, inner_w, 28};
        push(PanelHit::Details, left + inner_w - 76, y, 76, 28);
        y += 28 + pad;
        layout.height = y;
    };

    if (fixed_h <= 0) {
        PanelLayout full;
        place(full, CompactLevel::Full, -1, 0);
        if (avail_h >= full.height) return full;
        PanelLayout no_chart;
        place(no_chart, CompactLevel::NoChart, -1, 0);
        if (avail_h >= no_chart.height) return no_chart;
        PanelLayout short_rows;
        place(short_rows, CompactLevel::ShortRows, -1, 0);
        if (avail_h >= short_rows.height) return short_rows;
        // Measure everything but the rows, then give the rows what is left.
        PanelLayout scrolling;
        place(scrolling, CompactLevel::ScrollRows, 0, 0);
        const int fixed = scrolling.height - scrolling.row_viewport.h;
        place(scrolling, CompactLevel::ScrollRows, avail_h - fixed, 0);
        if (scrolling.height > avail_h) scrolling.height = std::max(avail_h, 200);
        return scrolling;
    }

    // A fixed height: the card keeps it whatever the content. Content that is shorter leaves space
    // under the rows; content that is taller scrolls the rows and keeps the chart while at least two
    // rows still show, and only then gives up the chart and taller rows as above.
    const int target = std::min(fixed_h, avail_h);
    PanelLayout natural = layout_panel(model, expanded_row, target, inactive_open, 0);
    if (natural.compact == CompactLevel::Full && natural.height <= target) {
        place(natural, CompactLevel::Full, -1, target - natural.height);
        return natural;
    }
    PanelLayout chart_scroll;
    place(chart_scroll, CompactLevel::Full, 0, 0);
    if (!model.no_logs_anywhere) {
        const int view_h = target - (chart_scroll.height - chart_scroll.row_viewport.h);
        if (view_h >= 2 * chart_scroll.row_height) {
            place(chart_scroll, CompactLevel::Full, view_h, 0);
            // End the viewport between rows, or between the lines of the open row, so the rows show no
            // half line before they are scrolled; the rest of the height goes under the viewport.
            int fits = 0;
            for (const int id : chart_scroll.row_order) {
                const bool inactive = id == static_cast<int>(PanelHit::Inactive);
                const int index = id - static_cast<int>(PanelHit::RowBase);
                const DipRect r = inactive ? chart_scroll.inactive : chart_scroll.rows[static_cast<std::size_t>(index)];
                if (r.bottom() <= view_h) fits = std::max(fits, r.bottom());
                if (!inactive && index == expanded_row) {
                    for (int line = r.y + chart_scroll.row_height + 2 + 14; line <= std::min(r.bottom(), view_h);
                         line += 14)
                        fits = std::max(fits, line);
                }
            }
            if (fits > 0 && fits < view_h) place(chart_scroll, CompactLevel::Full, fits, view_h - fits);
            return chart_scroll;
        }
    }
    if (natural.height < target) {
        const int spacer = target - natural.height;
        if (natural.scroll_rows)
            place(natural, natural.compact, natural.row_viewport.h + spacer, 0);
        else
            place(natural, natural.compact, -1, spacer);
    }
    return natural;
}

// The tallest a card grows, in DIPs, before its rows scroll.
constexpr int kCardMaxHeight = 560;

// The height to keep the card at while it is open: the tallest natural height of the periods it can
// show (Today, Week and Month, no row expanded), capped at kCardMaxHeight and at what the screen allows.
// Other periods, an expanded row and a listed Inactive group use this height too.
inline int stable_card_height(std::initializer_list<int> natural_heights, int avail_h) {
    int tallest = 0;
    for (const int h : natural_heights) tallest = std::max(tallest, h);
    return std::min({tallest, kCardMaxHeight, avail_h});
}

// The air between a hover or focus ring and the text or dot it surrounds, in DIPs.
constexpr int kRingAir = 6;

// The hover and focus ring of the card control `id`, in card DIPs. `r` is the control's rectangle as
// it is drawn (a scrolling row already shifted and clipped to the viewport). The ring's stroke, 1 DIP
// or 2 in high contrast, is centred on the edges of the returned rectangle, so two rings 2 DIPs apart
// touch at most.
//
// Period segments, rows and chart bars tile their band with no gap, so their rings sit 1 DIP inside
// every edge they share with a neighbour, and two neighbours' rings never cross. Where a segment or
// a row meets the card's padding instead, its ring reaches kRingAir DIPs into the padding, clear of
// the text or dot that starts at that edge. Scrolling rows reach only 1 DIP to the right: the scroll
// bar starts 2 DIPs right of the viewport and keeps its own ring 1 DIP inside its slot. Every other
// control has no neighbour within 2 DIPs and is ringed on its own rectangle.
inline DipRect control_ring(const PanelLayout& layout, int id, DipRect r) {
    int left = r.x, top = r.y, right = r.right(), bottom = r.bottom();
    const auto is = [&](PanelHit hit) { return id == static_cast<int>(hit); };
    const int row_base = static_cast<int>(PanelHit::RowBase);
    if (is(PanelHit::RangeToday) || is(PanelHit::RangeWeek) || is(PanelHit::RangeMonth) || is(PanelHit::RangeMore)) {
        left = r.x == layout.periods.x ? left - kRingAir : left + 1;
        right = r.right() == layout.periods.right() ? right + kRingAir : right - 1;
        top += 1;
        bottom -= 1;
    } else if ((id >= row_base && id < row_base + kSourceCount) || is(PanelHit::Inactive)) {
        left -= kRingAir;
        right += layout.scroll_rows ? 1 : kRingAir;
        top += 1;
        bottom -= 1;
    } else if (id >= static_cast<int>(PanelHit::BarBase) &&
               id < static_cast<int>(PanelHit::BarBase) + static_cast<int>(layout.bars.size())) {
        left += 1;
        right -= 1;
    }
    return DipRect{left, top, std::max(0, right - left), std::max(0, bottom - top)};
}

// Where a period segment's label starts: kRingAir DIPs inside its ring. More is right-aligned instead.
inline int period_label_left(const PanelLayout& layout, int id, DipRect slot) {
    return control_ring(layout, id, slot).x + kRingAir;
}

// The chart's tip for the hovered bar `bar` (an index into layout.bars), in card DIPs: a box `tip_w`
// wide (at most the chart's width) and kChartTipHeight tall that stays inside the chart and below its
// title, so the title stays readable (issue #180). `bar_top` is the y where the drawn bar starts. The
// tip sits centred over the bar when there is room between the title and the bar; for a taller bar it
// sits just below the title, beside the bar when it fits there, otherwise centred on it.
constexpr int kChartTipHeight = 16;
inline DipRect chart_tip(const PanelLayout& layout, int bar, int bar_top, int tip_w) {
    const DipRect& chart = layout.chart;
    const DipRect& slot = layout.bars[static_cast<std::size_t>(bar)].rect;
    const int w = std::clamp(tip_w, 0, chart.w);
    const int top = chart.y + kChartTipHeight + 2;  // the title's line and 2 DIPs of air
    const int centred = std::clamp(slot.x + slot.w / 2 - w / 2, chart.x, chart.right() - w);
    if (bar_top - 2 - kChartTipHeight >= top)
        return DipRect{centred, bar_top - 2 - kChartTipHeight, w, kChartTipHeight};
    int x = centred;
    if (slot.right() + 2 + w <= chart.right())
        x = slot.right() + 2;
    else if (slot.x - 2 - w >= chart.x)
        x = slot.x - 2 - w;
    return DipRect{x, top, w, kChartTipHeight};
}

}  // namespace burndot
