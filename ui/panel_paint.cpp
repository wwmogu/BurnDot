#include "panel_paint.hpp"
#include "bite_mark.hpp"
#include "pixel_paint.hpp"
#include "utf.hpp"
#include "view_text.hpp"
#include "burndot/i18n.hpp"
#include "burndot/report.hpp"

namespace ui {
namespace {
using burndot::DipRect;
using burndot::PanelHit;
D2D1_RECT_F box(DipRect r) {
    auto f = [](int n) { return static_cast<float>(n + theme::shadow); };
    return {f(r.x), f(r.y), f(r.right()), f(r.bottom())};
}
const char* extra_label(burndot::PanelPeriod p) {
    using P = burndot::PanelPeriod;
    switch (p) {
        case P::Yesterday:
            return "yesterday";
        case P::Last7:
            return "last7";
        case P::Last30:
            return "last30";
        case P::ThisYear:
            return "thisYear";
        case P::All:
            return "allRange";
        case P::Custom:
            return "customRange";
        default:
            return "moreRanges";
    }
}
std::wstring notice_text(const burndot::PanelNotice& n, std::string_view lang) {
    using K = burndot::NoticeKind;
    const char* id = "notSaving";
    switch (n.kind) {
        case K::PartialLogs:
            id = "partialLogs";
            break;
        case K::SkippedLogs:
            id = "skippedCount";
            break;
        case K::UnpricedModels:
            id = "unpricedCount";
            break;
        case K::ScanFailed:
            id = "scanFailedKeep";
            break;
        case K::BadSetting:
            return widen(n.detail);
        case K::NotSaving:
            break;
    }
    auto text = widen(burndot::tr(lang, id));
    const auto i = text.find(L"{n}");
    if (i != std::wstring::npos) text.replace(i, 3, std::to_wstring(n.count));
    return text;
}
// The size of the icon font (ui::create_text_formats): its glyphs are about this many DIPs across, and
// the pixel style draws its icons near that size.
constexpr float icon_glyph_dips = 13;
D2D1_POINT_2F center(D2D1_RECT_F r) { return {(r.left + r.right) / 2, (r.top + r.bottom) / 2}; }

// A one-DIP hairline along the top edge of `y` (in card DIPs) across the content width. The pixel style
// draws it whole device pixels thick.
void hairline(Canvas& c, float left, float right, float y) {
    if (pixel::active())
        pixel::hairline(*c.target(), c.brush(Role::Border), left, right, y);
    else
        c.fill({left, y, right, y + 1}, Role::Border);
}

// A filled rectangle with corners of `radius` DIPs; the pixel style fills it on whole device pixels with
// each corner cut by one cell, like its outline.
void plate(Canvas& c, D2D1_RECT_F r, float radius, Role color) {
    if (pixel::active())
        pixel::fill_notched(*c.target(), c.brush(color), r);
    else
        c.round(r, radius, color);
}

// A 1 DIP outline (2 in high contrast) just inside `r` with corners of `radius` DIPs; the pixel style
// draws it one cell thick with notched corners (pixel::outline).
void outline(Canvas& c, D2D1_RECT_F r, float radius, Role color) {
    if (pixel::active())
        pixel::outline(*c.target(), c.brush(color), r);
    else
        c.round({r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f}, radius, color, true);
}

// The pixel style's hard shadow: solid, without blur, so that no soft edge is left around the card.
constexpr float kPixelShadowAlpha = 0.85f;

// The pixel style's card body: its surface and border as a rectangle whose corners are cut by a staircase
// of card_radius cells (burndot::notched_rect, the cell 2 DIPs in whole device pixels), and outside high
// contrast a hard shadow of the same shape kPixelShadowCells cells right and down. Nothing is drawn
// outside these shapes, so the layered window's alpha follows the notched outline. The shadow stays
// inside the window's 14 DIP margin at every scale.
void pixel_frame(ID2D1RenderTarget& rt, BrushCache& colors, D2D1_RECT_F body) {
    const pixel::Aliased aliased(rt);
    const float scale = pixel::scale_of(rt);
    const int cell = pixel::cell_px(scale);
    const int steps = static_cast<int>(std::lround(theme::skin.metrics.card_radius));
    const auto p = pixel::snap(body, scale);
    const int w = p.x1 - p.x0, h = p.y1 - p.y0;
    ID2D1SolidColorBrush* shade = nullptr;
    if (!theme::high_contrast() &&
        SUCCEEDED(rt.CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, kPixelShadowAlpha), &shade))) {
        pixel::fill_runs(rt, shade, burndot::notched_shadow(w, h, steps, cell, burndot::kPixelShadowCells * cell), p.x0,
                         p.y0, 1, scale);
        shade->Release();
    }
    if (auto* brush = colors.get(&rt, Role::Surface))
        pixel::fill_runs(rt, brush, burndot::notched_rect(w, h, steps, cell), p.x0, p.y0, 1, scale);
    if (auto* brush = colors.get(&rt, Role::Border))
        pixel::fill_runs(rt, brush, burndot::notched_frame(w, h, steps, cell, theme::high_contrast() ? 2 : 1), p.x0,
                         p.y0, 1, scale);
}

void chart(Canvas& c, IDWriteFactory* dw, IDWriteTextFormat* font, const CardScene& scene, int hover) {
    const auto r = box(scene.layout.chart);
    auto title = widen(burndot::tr(scene.settings.language, "chart"));
    double peak = 0.01;
    for (const auto& d : scene.days) peak = std::max(peak, d.cost);
    const auto& bars = scene.layout.bars;
    if (!scene.days.empty() && !bars.empty()) {
        const std::size_t count = std::min(bars.size(), scene.days.size());
        // The newest day is last; it alone takes the accent.
        const std::size_t first_day = scene.days.size() - count;
        // The pixel style lays the columns out together on whole device pixels with one gap. Each column
        // keeps a pixel of air inside the one-cell hover ring of its slot, drawn as the window draws it
        // (burndot::control_ring, pixel::outline), so the ring surrounds it (burndot::chart_columns).
        // Should that not fit, each column ends at its smooth right edge rounded and starts one gap after
        // the previous one (burndot::snap_bar_segments).
        std::vector<burndot::PixelSpan> columns;
        if (pixel::active()) {
            const float scale = pixel::scale_of(*c.target());
            std::vector<burndot::PixelSpan> rings;
            std::vector<int> widths;
            for (const auto& bar : bars) {
                const auto ring = pixel::snap(box(burndot::control_ring(scene.layout, bar.id, bar.rect)), scale);
                rings.push_back({ring.x0, ring.x1});
                widths.push_back(bar.rect.w - 6);
            }
            columns = burndot::chart_columns(rings, pixel::cell_px(scale));
            if (columns.empty())
                columns = burndot::snap_bar_segments(widths, box(bars.front().rect).left + 3, 6, scale);
        }
        for (std::size_t i = 0; i < count; ++i) {
            const auto slot = box(bars[i].rect);
            const float h = static_cast<float>(scene.days[first_day + i].cost / peak) * (slot.bottom - slot.top);
            const Role color = static_cast<int>(i) == hover ? Role::Ink
                               : i + 1 == count             ? Role::Accent
                                                            : Role::ChartBar;
            if (h <= 0) continue;
            if (pixel::active()) {
                // Square-ended columns on whole device pixels, at least 1 pixel tall.
                auto& rt = *c.target();
                const pixel::Aliased aliased(rt);
                const float scale = pixel::scale_of(rt);
                const int x0 = columns[i].x0, x1 = columns[i].x1;
                const int bottom = burndot::snap_px(slot.bottom, scale);
                const int height = std::max(1, static_cast<int>(std::lround(h * scale)));
                pixel::fill_px(rt, c.brush(color), x0, bottom - height, x1 - x0, height, scale);
            } else {
                c.fill({slot.left + 3, slot.bottom - h, slot.right - 3, slot.bottom}, color);
            }
        }
        if (hover >= 0 && hover < static_cast<int>(count)) {
            const auto& day = scene.days[first_day + static_cast<std::size_t>(hover)];
            title = widen(day.date + "  " + grouped(day.tokens) + "  " + money_full(day.cost));
            // Pixel text: the tip is as wide as its text and keeps two cells of air on each side.
            const float right =
                c.pixel_text() ? r.left + 2 * pixel_text_air(c) + c.measure(dw, font, title) : r.left + 260;
            plate(c, {r.left, r.top, std::min(right, r.right), r.top + 16}, theme::skin.metrics.control_radius,
                  Role::Border);
        }
    }
    const float text_left = c.pixel_text() ? r.left + pixel_text_air(c) : r.left + 2;
    c.text(title, font, {text_left, r.top, r.right, r.top + 16}, Role::InkMuted);
}
}  // namespace
void paint_card(ID2D1RenderTarget& rt, IDWriteFactory* dw, PanelWindow& panel, BrushCache& colors, const CardScene& s,
                CardFonts font, PixelText* text) {
    const auto& l = s.layout;
    const auto& m = s.model;
    const auto tr = [&](const char* id) { return widen(burndot::tr(s.settings.language, id)); };
    const auto rect = [&](PanelHit id) {
        for (const auto& b : l.focus)
            if (b.id == static_cast<int>(id)) return box(b.rect);
        return D2D1_RECT_F{};
    };
    const float margin = static_cast<float>(theme::shadow);
    const float card_radius = theme::skin.metrics.card_radius;
    const float control_radius = theme::skin.metrics.control_radius;
    const float left = margin + 16, right = margin + static_cast<float>(l.width) - 16;
    const auto size = rt.GetSize();
    const bool pixel_style = pixel::active();
    if (pixel_style) {
        pixel_frame(rt, colors, {margin, margin, size.width - margin, size.height - margin});
    } else {
        ID2D1SolidColorBrush* shade = nullptr;
        if (!theme::high_contrast() && SUCCEEDED(rt.CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.28f), &shade))) {
            rt.FillRoundedRectangle(
                D2D1::RoundedRect({margin + 2, margin + 5, size.width - margin + 2, size.height - margin + 4},
                                  card_radius, card_radius),
                shade);
            shade->Release();
        }
        const auto body =
            D2D1::RoundedRect({margin, margin, size.width - margin, size.height - margin}, card_radius, card_radius);
        if (auto* brush = colors.get(&rt, Role::Surface)) rt.FillRoundedRectangle(body, brush);
        if (auto* brush = colors.get(&rt, Role::Border))
            rt.DrawRoundedRectangle(body, brush, theme::high_contrast() ? 2.f : 1.f);
    }
    // The pixel style draws the card's text as pixel text and lays it out by the same measure.
    const bool chinese = std::string_view(s.settings.language).starts_with("zh");
    Canvas c(&rt, pixel_style ? text : nullptr, chinese);

    // Header: the mark, the name, and when the numbers were read. The scan state is said in words
    // after the time (reading, failed), not by colour alone. The pixel style's mark is 16 DIPs (8 cells of
    // 2 DIPs), the most that keeps clear of the name at head.left + 22.
    const auto head = box(l.header);
    if (pixel_style && !theme::skin.mark.empty()) {
        const pixel::Aliased aliased(rt);
        pixel::draw_mark(rt, c.brush(Role::Accent), theme::skin.mark, {head.left + 8, head.top + 11}, 16);
    } else {
        draw_bite_mark(rt, c.brush(Role::Accent), {head.left + 7, head.top + 11}, 14);
    }
    c.aligned(tr("title"), font.title, {head.left + 22, head.top, head.right - 100, head.top + 22}, Role::Ink,
              DWRITE_TEXT_ALIGNMENT_LEADING);
    const auto updated = tr("updated") + L" " + s.age;
    const D2D1_RECT_F sub_line{head.left + 22, head.top + 22, head.right - 100, head.top + 38};
    c.aligned(updated, font.row.detail, sub_line, Role::InkMuted, DWRITE_TEXT_ALIGNMENT_LEADING);
    std::wstring state;
    Role state_color = Role::InkMuted;
    if (s.failed) {
        state = tr("capFailed");
        state_color = Role::Error;
    } else if (s.loading) {
        state = tr("refreshing");
        if (m.progress_total > 0)
            state += L" " + std::to_wstring(std::clamp(m.progress_done * 100 / m.progress_total, 0, 100)) + L"%";
        state_color = Role::Accent;
    }
    if (!state.empty()) {
        const float x = sub_line.left + c.measure(dw, font.row.detail, updated);
        c.aligned(L" · " + state, font.row.detail, {x, sub_line.top, sub_line.right, sub_line.bottom}, state_color,
                  DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    // The pixel style draws the icons from cells (burndot/pixel_icons.hpp) where the font centres its glyphs.
    const struct {
        PanelHit id;
        const wchar_t* glyph;  // Segoe MDL2 Assets
        burndot::PixelIcon pixel;
    } icons[] = {{PanelHit::Refresh, L"", burndot::PixelIcon::Refresh},
                 {PanelHit::Settings, L"", burndot::PixelIcon::Settings},
                 {PanelHit::Close, L"", burndot::PixelIcon::Close}};
    for (const auto& icon : icons) {
        const auto r = rect(icon.id);
        if (pixel_style)
            pixel::draw_icon(rt, c.brush(Role::InkMuted), icon.pixel, center(r), icon_glyph_dips);
        else
            c.centered(icon.glyph, font.icon, r, Role::InkMuted);
    }
    hairline(c, left, right, head.bottom + 4);

    // Period row: quiet text segments, the selected one in ink with a 2 DIP underline (two cells in the
    // pixel style).
    using P = burndot::PanelPeriod;
    const PanelHit selected = s.period == P::Today       ? PanelHit::RangeToday
                              : s.period == P::ThisWeek  ? PanelHit::RangeWeek
                              : s.period == P::ThisMonth ? PanelHit::RangeMonth
                                                         : PanelHit::RangeMore;
    const auto band = box(l.periods);
    hairline(c, left, right, band.bottom - 1);
    const struct {
        PanelHit id;
        const char* key;
    } periods[] = {{PanelHit::RangeToday, "today"},
                   {PanelHit::RangeWeek, "week"},
                   {PanelHit::RangeMonth, "month"},
                   {PanelHit::RangeMore, extra_label(s.period)}};
    for (const auto& period : periods) {
        const auto slot = rect(period.id);
        const bool on = period.id == selected;
        IDWriteTextFormat* face = on ? font.strong : font.row.body;
        const auto label = tr(period.key);
        const float w = c.measure(dw, face, label);
        // The label keeps clear of the segment's hover and focus ring, which stays inside the slot.
        DipRect cell{};
        for (const auto& b : l.focus)
            if (b.id == static_cast<int>(period.id)) cell = b.rect;
        float x =
            slot.left + static_cast<float>(burndot::period_label_left(l, static_cast<int>(period.id), cell) - cell.x);
        if (period.id == PanelHit::RangeMore) {
            // Right-aligned with its chevron, which says it opens a menu. Pixel text keeps two cells from the
            // chevron's real left edge.
            const float chevron_y = (slot.top + slot.bottom) / 2 + 1;
            x = c.pixel_text() ? pixel_chevron_left(c, slot.right - 4, chevron_y, Chevron::Down) - pixel_text_air(c) - w
                               : slot.right - 12 - w;
            paint_chevron(c, slot.right - 4, chevron_y, Chevron::Down, on ? Role::Ink : Role::InkMuted);
        }
        c.aligned(label, face, {x, slot.top, slot.right, slot.bottom}, on ? Role::Ink : Role::InkMuted,
                  DWRITE_TEXT_ALIGNMENT_LEADING);
        if (on && pixel_style) {
            // Two cells (4 DIPs at 100%) whose bottom row is the hairline's bottom row, which stays 1 DIP.
            const float scale = pixel::scale_of(rt);
            const auto hair = pixel::hairline(rt, nullptr, x, x + w, band.bottom - 1);
            const int thick = 2 * pixel::cell_px(scale);
            const pixel::Aliased aliased(rt);
            pixel::fill_px(rt, c.brush(Role::Ink), hair.x0, hair.y1 - thick, hair.x1 - hair.x0, thick, scale);
        } else if (on) {
            c.fill({x, band.bottom - 2, x + w, band.bottom}, Role::Ink);
        }
    }

    // The total, its estimate chip, and the cost-mode menu button at the right end of the line.
    const auto total = box(l.total);
    const auto hero = widen(money_short(m.hero_cost));
    c.aligned(hero, font.hero, total, Role::Ink, DWRITE_TEXT_ALIGNMENT_LEADING);
    const auto mode_box = rect(PanelHit::CostMode);
    if (m.hero_estimated) {
        const float x = total.left + c.measure(dw, font.hero, hero) + 8;
        paint_chip(c, dw, font.row.tag, tr("est"), x, (total.top + total.bottom) / 2 + 1, mode_box.left, Role::Border,
                   Role::InkMuted);
    }
    const char* mode_key = s.settings.cost_mode == "display"     ? "segLogged"
                           : s.settings.cost_mode == "calculate" ? "segTable"
                                                                 : "segAuto";
    // The pixel chevron is 10 DIPs wide, 3 more than the smooth one: 2 DIPs further left, it keeps a pixel of
    // air inside the button's one-cell ring. Pixel text ends two cells before it.
    const float mode_chevron_x = mode_box.right - (pixel_style ? 8.f : 6.f);
    const float mode_chevron_y = (mode_box.top + mode_box.bottom) / 2 + 1;
    const float mode_text_right =
        c.pixel_text() ? pixel_chevron_left(c, mode_chevron_x, mode_chevron_y, Chevron::Down) - pixel_text_air(c)
                       : mode_box.right - 16;
    c.aligned(tr(mode_key), font.row.body, {mode_box.left, mode_box.top, mode_text_right, mode_box.bottom},
              Role::InkMuted, DWRITE_TEXT_ALIGNMENT_TRAILING);
    paint_chevron(c, mode_chevron_x, mode_chevron_y, Chevron::Down, Role::InkMuted);
    auto sub = widen(grouped(m.hero_tokens)) + L" " + tr("capTokens");
    if (!m.range_begin.empty()) sub += L" · " + widen(m.range_begin) + L" → " + widen(m.range_end);
    c.aligned(sub, font.row.detail, box(l.subtotal), Role::InkMuted, DWRITE_TEXT_ALIGNMENT_LEADING);
    if (m.show_no_usage) c.text(tr("noUsage"), font.row.detail, box(l.no_usage), Role::InkMuted);

    // Token share: one stacked bar in source order.
    std::int64_t share_total = 0;
    for (const auto& row : m.rows) share_total += std::max<std::int64_t>(row.tokens, 0);
    if (l.share.h > 0 && share_total > 0) {
        c.text(tr("tokenShare"), font.row.detail, box(l.share_label), Role::InkMuted);
        std::vector<std::int64_t> tokens;
        for (const auto& row : m.rows) tokens.push_back(row.tokens);
        const auto widths = burndot::token_share_widths(tokens, l.share.w);
        const auto bar = box(l.share);
        if (pixel_style) {
            // Square-ended segments on whole device pixels with equal gaps (burndot::snap_bar_segments).
            const pixel::Aliased aliased(rt);
            const float scale = pixel::scale_of(rt);
            const auto spans = burndot::snap_bar_segments(widths, bar.left, 2, scale);
            const int top = burndot::snap_px(bar.top, scale), bottom = burndot::snap_px(bar.bottom, scale);
            for (std::size_t i = 0; i < spans.size(); ++i) {
                if (spans[i].x1 <= spans[i].x0) continue;
                pixel::fill_px(rt, c.brush(burndot::source_role(m.rows[i].source)), spans[i].x0, top,
                               spans[i].x1 - spans[i].x0, bottom - top, scale);
            }
        }
        float x = bar.left;
        for (std::size_t i = 0; i < widths.size() && !pixel_style; ++i) {
            if (widths[i] <= 0) continue;
            const float w = static_cast<float>(widths[i]);
            c.fill({x, bar.top, x + w, bar.bottom}, burndot::source_role(m.rows[i].source));
            x += w + 2;
        }
    }

    if (m.no_logs_anywhere) {
        auto b = rect(PanelHit::ShowFolders);
        outline(c, b, control_radius, Role::Border);
        c.centered(tr("showFolders"), font.row.detail, b, Role::Ink);
        c.aligned(tr("noAgentLogs"), font.row.detail, {b.right + 8, b.top, right, b.bottom}, Role::InkMuted,
                  DWRITE_TEXT_ALIGNMENT_LEADING);
    } else {
        const auto view = box(l.row_viewport);
        const int shift = l.scroll_rows ? l.row_viewport.y - s.row_scroll : 0;
        // The pixel style clips on whole pixels, so no row line is half covered at the viewport's edges.
        if (l.scroll_rows)
            rt.PushAxisAlignedClip(view, pixel_style ? D2D1_ANTIALIAS_MODE_ALIASED : D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        float end = view.top;
        for (const int id : l.row_order) {
            const bool toggle = id == static_cast<int>(PanelHit::Inactive);
            const auto index = static_cast<std::size_t>(id - static_cast<int>(PanelHit::RowBase));
            if (!toggle && index >= m.rows.size()) continue;
            auto r = toggle ? l.inactive : l.rows[index];
            r.y += shift;
            const auto at = box(r);
            end = std::max(end, at.bottom);
            if (l.scroll_rows && !r.overlaps(l.row_viewport)) continue;
            hairline(c, left, right, at.top);
            if (toggle) {
                auto label = tr("inactiveCount");
                const auto pos = label.find(L"{n}");
                if (pos != std::wstring::npos) label.replace(pos, 3, std::to_wstring(l.inactive_count));
                const float mid = at.top + static_cast<float>(l.row_height) / 2;
                const float label_right =
                    c.pixel_text() ? pixel_chevron_left(c, at.right - 5, mid, Chevron::Down) - pixel_text_air(c)
                                   : at.right - 20;
                c.aligned(label, font.row.body,
                          {at.left, at.top, label_right, mid + static_cast<float>(l.row_height) / 2}, Role::InkMuted,
                          DWRITE_TEXT_ALIGNMENT_LEADING);
                paint_chevron(c, at.right - 5, mid, l.inactive_open ? Chevron::Up : Chevron::Down, Role::InkMuted);
            } else {
                paint_row(c, dw, font.row, m.rows[index], at, l.row_height, l.expanded_row == static_cast<int>(index),
                          share_total, s.settings.language);
            }
        }
        if (!l.row_order.empty()) hairline(c, left, right, std::min(end, view.bottom) - 1);
        if (l.scroll_rows) rt.PopAxisAlignedClip();
    }
    if (l.show_chart) chart(c, dw, font.row.detail, s, panel.input.hover - static_cast<int>(PanelHit::BarBase));

    // Notices: a sign and the text in the warning colour on a raised strip.
    for (std::size_t i = 0; i < std::min<std::size_t>(2, m.notices.size()); ++i) {
        const auto b = rect(static_cast<PanelHit>(static_cast<int>(PanelHit::NoticeBase) + static_cast<int>(i)));
        if (b.bottom <= b.top) continue;
        plate(c, b, control_radius, Role::SurfaceRaised);
        outline(c, b, control_radius, Role::Border);
        const D2D1_RECT_F sign{b.left + 6, b.top, b.left + 26, b.bottom};
        if (pixel_style)
            pixel::draw_icon(rt, c.brush(Role::Warning), burndot::PixelIcon::Warning, center(sign), icon_glyph_dips);
        else
            c.centered(L"", font.icon, sign, Role::Warning);
        c.aligned(notice_text(m.notices[i], s.settings.language), font.row.body,
                  {b.left + 30, b.top, b.right - 8, b.bottom}, Role::Warning, DWRITE_TEXT_ALIGNMENT_LEADING);
    }

    // Footer: the disclaimer and a quiet Details button on one line.
    const auto details = rect(PanelHit::Details);
    const auto foot = box(l.footer);
    c.aligned(tr("footer"), font.row.detail, {foot.left, foot.top, details.left - 8, foot.bottom}, Role::InkMuted,
              DWRITE_TEXT_ALIGNMENT_LEADING);
    outline(c, details, control_radius, Role::Border);
    c.centered(tr("details"), font.row.body, details, Role::Ink);
    panel.controls(&rt);
    panel.overlay(&rt);
}
}  // namespace ui
