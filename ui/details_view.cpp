// What the Details window shows: the kit controls, and the total, chart and legend drawn around them. No
// window of its own, so burndot_card_shots draws it too (preview). The window itself is details_window.cpp.
#include "details_window.hpp"
#include "details_layout.hpp"
#include "pixel_paint.hpp"
#include "ui_strings.hpp"
#include "utf.hpp"
#include "view_text.hpp"
#include "burndot/geometry.hpp"
#include "burndot/source.hpp"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>

namespace ui {
using namespace details_detail;
namespace {
using burndot::DipRect;
using burndot::KitKind;

D2D1_RECT_F rf(DipRect r) {
    return D2D1::RectF(static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.right()),
                       static_cast<float>(r.bottom()));
}

std::wstring fill(std::wstring text, std::wstring_view key, const std::wstring& value) {
    const auto at = text.find(key);
    if (at != std::wstring::npos) text.replace(at, key.size(), value);
    return text;
}

double value_of(const burndot::UsageTotal& total, bool tokens) {
    return tokens ? static_cast<double>(total.tokens) : total.cost;
}

std::wstring amount(double value, bool tokens) {
    if (tokens) return widen(burndot::compact_count(static_cast<std::int64_t>(std::llround(value))));
    return widen(money_short(value));
}

// "+12%", "-8%", "0%".
std::wstring percent_change(double ratio) {
    const long long percent = std::llround(ratio * 100.0);
    std::wstring text = percent > 0 ? L"+" : L"";
    return text + std::to_wstring(percent) + L"%";
}

// "11-28" from 20261128.
std::wstring short_date(int ymd) {
    const std::string text = ymd_text(ymd);
    return widen(text.size() == 10 ? text.substr(5) : text);
}

// Whether a source used anything in the window.
bool used(const burndot::UsageTotal& total) { return total.tokens != 0 || total.cost != 0; }

}  // namespace

std::wstring DetailsWindow::label(const char* key) const {
    return widen(ui_string(settings ? settings->language : std::string("en"), key));
}

// ---- What the window shows ----

void DetailsWindow::build() {
    const int focus = page.focus();
    page.controls.clear();
    page.captions.clear();
    page.viewport = {0, kTop + 1, kWidth, kHeight - kBarHeight - kTop - 1};
    range = std::clamp(range, 0, burndot::kAnalysisWindowCount - 1);
    const auto add = [&](KitKind kind, int id, DipRect rect, std::wstring text, bool scrolls) -> kit::Control& {
        kit::Control c;
        c.kind = kind;
        c.id = id;
        c.rect = rect;
        c.text = std::move(text);
        c.scrolls = scrolls;
        page.controls.push_back(std::move(c));
        return page.controls.back();
    };
    const char* range_keys[] = {"days7", "days30", "days90"};
    static_assert(std::size(range_keys) == burndot::kAnalysisWindowCount, "a label for each range");
    auto& ranges = add(KitKind::Segmented, kRange, {kLeft, 16, 264, kRow}, {}, false);
    ranges.name = label("detailsRange");
    for (const char* key : range_keys) ranges.options.push_back(label(key));
    ranges.value = range;
    auto& metric = add(KitKind::Segmented, kMetric, {kRight - 180, 16, 180, kRow}, {}, false);
    metric.name = label("detailsShow");
    metric.options = {label("groupCost"), label("detailsTokens")};
    metric.value = tokens ? 1 : 0;
    page.captions.push_back(
        {{kLeft, kHeight - kBarHeight + 12, kRight - kLeft - 124, kRow}, label("footer"), true, false});
    add(KitKind::Button, kClose, {kRight - 108, kHeight - kBarHeight + 12, 108, kRow}, label("close"), false);

    int y = kTop + 1 + 16;
    layout = {};
    if (!analysis || !analysis->valid) {
        page.captions.push_back({{kLeft, y, kRight - kLeft, kRow}, label("detailsWaiting"), true});
        page.relayout();
        if (focus) page.set_focus(focus);
        return;
    }
    const auto& w = analysis->windows[static_cast<std::size_t>(range)];
    const double now = value_of(w.total, tokens);
    const double before = value_of(w.previous, tokens);
    const std::wstring days = std::to_wstring(w.days);
    std::wstring change;
    if (const auto ratio = burndot::change_ratio(now, before))
        change = fill(fill(label("detailsChange"), L"{p}", percent_change(*ratio)), L"{n}", days);
    else
        change = fill(label("detailsNoBefore"), L"{n}", days);

    auto& header = add(KitKind::Header, kTrendHeader, {kLeft, y, kRight - kLeft, 28}, label("detailsTrend"), true);
    // A screen reader hears the numbers the chart and the total show.
    header.name =
        label("detailsTrend") + L", " + label(range_keys[range]) + L": " + amount(now, tokens) + L", " + change;
    y += 36;
    layout.total_y = y;
    y += 40;
    page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, change, !burndot::change_ratio(now, before), true});
    y += 22;
    page.captions.push_back({{kLeft, y, kRight - kLeft, 20},
                             fill(fill(label("detailsSpan"), L"{from}", widen(ymd_text(w.from_ymd))), L"{to}",
                                  widen(ymd_text(w.until_ymd))),
                             true,
                             true});
    y += 22;
    // The line is said only for cost, but its room stays with tokens too, so that the chart does not move.
    if (w.total.unpriced) {
        kit::Caption note{{kLeft, y, kRight - kLeft, 20}, tokens ? std::wstring() : label("detailsUnpriced")};
        note.role = Role::Warning;
        page.captions.push_back(note);
        y += 22;
    }
    y += 10;
    layout.chart = {kLeft, y, kRight - kLeft, kChartHeight};
    y += kChartHeight + 24;  // the bars and the dates under them
    int shown = 0;
    for (const auto& total : w.sources) shown += used(total) ? 1 : 0;
    layout.legend_y = y;
    y += (shown + kLegendColumns - 1) / kLegendColumns * kLegendRow;
    // Nothing to draw: it keeps the scroll area as tall as the chart and the legend.
    page.captions.push_back({{kLeft, layout.chart.y, 1, y - layout.chart.y}, L""});
    page.relayout();
    if (focus) page.set_focus(focus);
}

void DetailsWindow::paint(ID2D1RenderTarget& rt, const Fonts& fonts, PixelText* text) {
    const bool chinese = settings && settings->language == "zh";
    Canvas c(&rt, pixel::active() ? text : nullptr, chinese);
    c.fill(D2D1::RectF(0, kTop, kWidth, kTop + 1), Role::Border);
    c.fill(D2D1::RectF(0, kHeight - kBarHeight, kWidth, kHeight - kBarHeight + 1), Role::Border);
    page.paint(rt, fonts.kit, text, chinese);
    if (!analysis || !analysis->valid) return;
    const auto& w = analysis->windows[static_cast<std::size_t>(range)];
    const float off = static_cast<float>(page.scroll.offset);
    rt.PushAxisAlignedClip(rf(page.viewport), D2D1_ANTIALIAS_MODE_ALIASED);

    // The total.
    c.aligned(amount(value_of(w.total, tokens), tokens), fonts.big,
              D2D1::RectF(kLeft, layout.total_y - off, kRight, layout.total_y + 40 - off), Role::Ink,
              DWRITE_TEXT_ALIGNMENT_LEADING);

    // The chart: one bar a day, stacked by source in source order.
    const DipRect chart = layout.chart;
    const float top = static_cast<float>(chart.y) - off;
    const float plot_top = top + kChartLabel;
    const float plot_bottom = top + static_cast<float>(chart.h);
    // The tallest bar stops a little under the scale line, so that its top stays visible.
    const float plot_h = plot_bottom - plot_top - 4;
    const int n = w.days;
    const int first = burndot::kAnalysisDays - n;
    double highest = 0;
    for (int d = 0; d < n; ++d) {
        double day = 0;
        for (const auto& source : analysis->days[static_cast<std::size_t>(first + d)].sources)
            day += value_of(source, tokens);
        highest = std::max(highest, day);
    }
    const float slot = static_cast<float>(chart.w) / static_cast<float>(n);
    const float bar = std::max(1.f, std::floor(slot * (n <= 30 ? 0.62f : 0.72f)));
    if (hover_day >= 0 && hover_day < n) {
        const float x = static_cast<float>(chart.x) + slot * static_cast<float>(hover_day);
        c.fill(D2D1::RectF(x, plot_top, x + slot, plot_bottom), Role::SurfaceRaised);
        // Edges too: in some palettes the raised surface is close to the window's.
        c.fill(D2D1::RectF(x, plot_top, x + 1, plot_bottom), Role::Border);
        c.fill(D2D1::RectF(x + slot - 1, plot_top, x + slot, plot_bottom), Role::Border);
    }
    // The label row above the bars: the scale on the left, the day under the mouse on the right, each in its
    // own part so that they never meet.
    const float split = static_cast<float>(chart.x) + static_cast<float>(chart.w) * 0.4f;
    c.fill(D2D1::RectF(static_cast<float>(chart.x), plot_top, static_cast<float>(chart.right()), plot_top + 1),
           Role::Border);
    c.aligned(highest > 0 ? amount(highest, tokens) : std::wstring(), fonts.kit.detail,
              D2D1::RectF(static_cast<float>(chart.x), top, split - 8, plot_top - 2), Role::InkMuted,
              DWRITE_TEXT_ALIGNMENT_LEADING);
    if (highest > 0) {
        for (int d = 0; d < n; ++d) {
            const auto& day = analysis->days[static_cast<std::size_t>(first + d)];
            const float x = std::round(static_cast<float>(chart.x) + slot * static_cast<float>(d) + (slot - bar) / 2);
            float base = plot_bottom;
            for (int s = 0; s < burndot::kSourceCount; ++s) {
                const double v = value_of(day.sources[static_cast<std::size_t>(s)], tokens);
                if (v <= 0) continue;
                const float h = static_cast<float>(v / highest) * plot_h;
                c.fill(D2D1::RectF(x, base - h, x + bar, base), burndot::source_role(static_cast<burndot::Source>(s)));
                base -= h;
            }
        }
    }
    c.fill(D2D1::RectF(static_cast<float>(chart.x), plot_bottom, static_cast<float>(chart.right()), plot_bottom + 1),
           Role::Border);
    // The day under the mouse, at the top right; otherwise nothing there.
    if (hover_day >= 0 && hover_day < n) {
        const auto& day = analysis->days[static_cast<std::size_t>(first + hover_day)];
        double total = 0;
        for (const auto& source : day.sources) total += value_of(source, tokens);
        c.aligned(widen(ymd_text(day.ymd)) + L"  " + amount(total, tokens), fonts.kit.detail,
                  D2D1::RectF(split, top, static_cast<float>(chart.right()), plot_top - 2), Role::Ink,
                  DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    // The first, middle and last day under the bars.
    const D2D1_RECT_F dates =
        D2D1::RectF(static_cast<float>(chart.x), plot_bottom + 4, static_cast<float>(chart.right()), plot_bottom + 20);
    c.aligned(short_date(analysis->days[static_cast<std::size_t>(first)].ymd), fonts.kit.detail, dates, Role::InkMuted,
              DWRITE_TEXT_ALIGNMENT_LEADING);
    if (n > 7) {
        // Centred under its own bar.
        const float mid = static_cast<float>(chart.x) + slot * (static_cast<float>(n / 2) + 0.5f);
        c.aligned(short_date(analysis->days[static_cast<std::size_t>(first + n / 2)].ymd), fonts.kit.detail,
                  D2D1::RectF(mid - 40, dates.top, mid + 40, dates.bottom), Role::InkMuted,
                  DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    c.aligned(short_date(analysis->days.back().ymd), fonts.kit.detail, dates, Role::InkMuted,
              DWRITE_TEXT_ALIGNMENT_TRAILING);

    // The legend: each source that has usage in the range, with its share.
    const double whole = value_of(w.total, tokens);
    const float column = static_cast<float>(kRight - kLeft) / kLegendColumns;
    int i = 0;
    for (const auto& spec : burndot::source_registry()) {
        const auto& total = w.sources[static_cast<std::size_t>(burndot::source_index(spec.id))];
        if (!used(total)) continue;
        const float x = static_cast<float>(kLeft) + column * static_cast<float>(i % kLegendColumns);
        const float y = static_cast<float>(layout.legend_y + (i / kLegendColumns) * kLegendRow) - off;
        c.fill(D2D1::RectF(x, y + 6, x + 10, y + 16), burndot::source_role(spec.id));
        std::wstring name = label(spec.label_key);
        if (whole > 0) {
            const double share = value_of(total, tokens) / whole;
            name += L"  " + (share > 0 && share < 0.005 ? std::wstring(L"<1%")
                                                        : std::to_wstring(std::llround(share * 100.0)) + L"%");
        }
        c.aligned(name, fonts.kit.body, D2D1::RectF(x + 16, y, x + column - 8, y + kLegendRow), Role::Ink,
                  DWRITE_TEXT_ALIGNMENT_LEADING);
        ++i;
    }
    rt.PopAxisAlignedClip();
}

bool DetailsWindow::hover_at(float x, float y) {
    int day = -1;
    if (analysis && analysis->valid && layout.chart.w > 0) {
        const int n = analysis->windows[static_cast<std::size_t>(range)].days;
        const float top = static_cast<float>(layout.chart.y - page.scroll.offset);
        const bool inside_view =
            y >= static_cast<float>(page.viewport.y) && y < static_cast<float>(page.viewport.bottom());
        if (inside_view && y >= top && y < top + static_cast<float>(layout.chart.h) &&
            x >= static_cast<float>(layout.chart.x) && x < static_cast<float>(layout.chart.right()))
            day = std::clamp(static_cast<int>((x - static_cast<float>(layout.chart.x)) * static_cast<float>(n) /
                                              static_cast<float>(layout.chart.w)),
                             0, n - 1);
    }
    if (day == hover_day) return false;
    hover_day = day;
    return true;
}

void DetailsWindow::preview(const burndot::Settings& data, const burndot::Analysis& usage, int window_index,
                            bool show_tokens, int hover) {
    settings = &data;
    analysis = &usage;
    range = window_index;
    tokens = show_tokens;
    page = {};
    build();
    hover_day = hover;
}

}  // namespace ui
