#include "panel_paint.hpp"
#include "utf.hpp"
#include "view_text.hpp"
#include "burndot/i18n.hpp"
#include "burndot/report.hpp"

namespace ui {
namespace {
using burndot::DipRect;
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
void chart(Canvas& c, IDWriteTextFormat* font, const CardScene& scene, int hover) {
    const auto r = box(scene.layout.chart);
    auto title = widen(burndot::tr(scene.settings.language, "chart"));
    double peak = 0.01;
    for (const auto& d : scene.days) peak = std::max(peak, d.cost);
    if (!scene.days.empty()) {
        const float slot = (r.right - r.left) / static_cast<float>(scene.days.size());
        const float height = r.bottom - r.top - 18;
        for (std::size_t i = 0; i < scene.days.size(); ++i) {
            const float x = r.left + slot * static_cast<float>(i);
            const float h = static_cast<float>(scene.days[i].cost / peak) * height;
            c.round({x + 2, r.bottom - h, x + slot - 2, r.bottom}, 2,
                    static_cast<int>(i) == hover ? Role::Ink : Role::ChartBar);
        }
        if (hover >= 0 && hover < static_cast<int>(scene.days.size())) {
            const auto& day = scene.days[static_cast<std::size_t>(hover)];
            title = widen(day.date + "  " + grouped(day.tokens) + "  " + money_full(day.cost));
            c.round({r.left, r.top, r.left + 260, r.top + 16}, 4, Role::Border);
        }
    }
    c.text(title, font, {r.left + 2, r.top, r.right, r.top + 16}, Role::InkMuted);
}
}  // namespace
void paint_card(ID2D1RenderTarget& rt, IDWriteFactory* dw, PanelWindow& panel, BrushCache& colors, const CardScene& s,
                CardFonts font) {
    const auto& l = s.layout;
    const auto& m = s.model;
    const auto tr = [&](const char* id) { return widen(burndot::tr(s.settings.language, id)); };
    const auto rect = [&](int id) {
        for (const auto& b : l.focus)
            if (b.id == id) return box(b.rect);
        return D2D1_RECT_F{};
    };
    const float margin = static_cast<float>(theme::shadow);
    const float card_radius = theme::skin.metrics.card_radius;
    const float left = margin + 16, right = margin + static_cast<float>(l.width) - 16;
    const auto size = rt.GetSize();
    ID2D1SolidColorBrush* shade = nullptr;
    if (!theme::high_contrast() && SUCCEEDED(rt.CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.28f), &shade))) {
        rt.FillRoundedRectangle(
            D2D1::RoundedRect({margin + 2, margin + 5, size.width - margin + 2, size.height - margin + 4}, card_radius,
                              card_radius),
            shade);
        shade->Release();
    }
    const auto body =
        D2D1::RoundedRect({margin, margin, size.width - margin, size.height - margin}, card_radius, card_radius);
    if (auto* brush = colors.get(&rt, Role::Surface)) rt.FillRoundedRectangle(body, brush);
    if (auto* brush = colors.get(&rt, Role::Border))
        rt.DrawRoundedRectangle(body, brush, theme::high_contrast() ? 2.f : 1.f);
    Canvas c(&rt);
    c.round({left, margin + 19, left + 10, margin + 29}, 5,
            s.failed    ? Role::Error
            : s.loading ? Role::Accent
                        : Role::Success);
    c.text(tr("title"), font.title, {left + 16, margin + 8, right - 96, margin + 32}, Role::Ink);
    c.text(tr("updated") + L" " + s.age, font.row.detail, {left + 16, margin + 30, right - 96, margin + 46},
           Role::InkMuted);
    using P = burndot::PanelPeriod;
    const int range = s.period == P::Today ? 10 : s.period == P::ThisWeek ? 11 : s.period == P::ThisMonth ? 12 : 16;
    Labels labels{tr("today"),     tr("week"), tr("month"), tr(extra_label(s.period)), tr("segAuto"), tr("segTable"),
                  tr("segLogged"), {},         {}};
    for (size_t i = 0; i < std::min<size_t>(2, m.notices.size()); ++i)
        labels[7 + i] = notice_text(m.notices[i], s.settings.language);
    panel.controls(&rt, font.row.detail, labels, range,
                   s.settings.cost_mode == "display"     ? 19
                   : s.settings.cost_mode == "calculate" ? 18
                                                         : 17);
    const float y = rect(17).bottom + 10;
    const auto hero = widen(money_short(m.hero_cost));
    c.text(hero, font.hero, {left, y, right, y + 36}, Role::Ink);
    if (m.hero_estimated) {
        const float x = left + Canvas::width(dw, font.hero, hero) + 8;
        const auto est = tr("est");
        const float end = x + Canvas::width(dw, font.row.tag, est) + 10;
        c.round({x, y + 8, end, y + 24}, 4, Role::InkMuted, true);
        c.text(est, font.row.tag, {x + 4, y + 9, end, y + 24}, Role::InkMuted);
    }
    auto sub = widen(grouped(m.hero_tokens)) + L" " + tr("capTokens");
    if (!m.range_begin.empty()) sub += L"  ·  " + widen(m.range_begin) + L" → " + widen(m.range_end);
    c.text(sub, font.row.detail, {left, y + 36, right, y + 52}, Role::InkMuted);
    if (m.show_no_usage) c.text(tr("noUsage"), font.row.detail, box(l.no_usage), Role::InkMuted);
    if (m.no_logs_anywhere) {
        auto b = rect(33);
        c.round(b, 8, Role::Accent, true);
        c.text(tr("showFolders"), font.row.detail, {b.left + 6, b.top + 5, b.right, b.bottom}, Role::Accent);
        c.text(tr("noAgentLogs"), font.row.detail, {b.right + 6, b.top + 5, right, b.bottom}, Role::InkMuted);
    } else {
        std::int64_t peak = 1;
        for (const auto& row : m.rows) peak = std::max(peak, row.tokens);
        if (l.scroll_rows) rt.PushAxisAlignedClip(box(l.row_viewport), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        for (std::size_t i = 0; i < l.rows.size() && i < m.rows.size(); ++i) {
            auto r = l.rows[i];
            if (l.scroll_rows) {
                r.y += l.row_viewport.y - s.row_scroll;
                if (!r.overlaps(l.row_viewport)) continue;
            }
            paint_row(c, dw, font.row, m.rows[i], box(r), l.row_height, l.expanded_row == static_cast<int>(i), peak,
                      s.settings.language);
        }
        if (l.scroll_rows) rt.PopAxisAlignedClip();
    }
    if (l.show_chart) chart(c, font.row.detail, s, panel.input.hover - 40);
    auto b = rect(30);
    c.text(tr("footer"), font.row.detail, {left, b.top - 16, right, b.top}, Role::InkMuted);
    c.round(b, theme::skin.metrics.control_radius, Role::Accent, true);
    c.centered(tr("details"), font.row.detail, b, Role::Accent);
    panel.overlay(&rt);
}
}  // namespace ui
