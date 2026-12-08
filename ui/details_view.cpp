// What the Details window shows: the kit controls, and the total, chart and legend drawn around them. No
// window of its own, so burndot_card_shots draws it too (preview). The window itself is details_window.cpp.
#include "details_window.hpp"
#include "details_layout.hpp"
#include "pixel_paint.hpp"
#include "ui_strings.hpp"
#include "utf.hpp"
#include "view_text.hpp"
#include "burndot/geometry.hpp"
#include "burndot/report.hpp"
#include "burndot/source.hpp"

#include <windowsx.h>

#include <algorithm>
#include <chrono>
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
    // The weekly limits are told against now; a preview keeps the instant it was given.
    if (hwnd)
        now_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
                .count();
    if (!analysis || !analysis->valid) {
        // A scan that finished but could not build the analysis says so instead of waiting forever.
        const bool failed = analysis && !analysis->error.empty();
        page.captions.push_back(
            {{kLeft, y, kRight - kLeft, kRow}, label(failed ? "detailsFailed" : "detailsWaiting"), true});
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
    y += 12;
    build_models(y);
    build_projects(y);
    build_cost(y);
    build_limits(y);
    page.relayout();
    if (focus) page.set_focus(focus);
}

// ---- The sections under the chart ----

namespace {
std::wstring share_text(double share) {
    if (share < 0) return {};
    if (share > 0 && share < 0.005) return L"<1%";
    return std::to_wstring(std::llround(share * 100.0)) + L"%";
}

kit::Control section_header(int id, int y, std::wstring text) {
    kit::Control header;
    header.kind = KitKind::Header;
    header.id = id;
    header.rect = {kLeft, y, kRight - kLeft, 28};
    header.text = std::move(text);
    return header;
}

kit::Caption right_caption(DipRect rect, std::wstring text, bool muted = false) {
    kit::Caption cap{rect, std::move(text), muted};
    cap.right = true;
    return cap;
}
}  // namespace

// One table of the models or the projects: a name, then tokens, cost and share in columns.
struct DetailsWindow::TableRow {
    std::wstring name;
    bool name_muted = false;
    std::wstring middle;  // muted, before the tokens (a project's sessions); may be empty
    int source_mask = 0;  // a dot per source after the name (models)
    burndot::UsageTotal usage;
};

void DetailsWindow::build_table(int& y, int header_id, const char* title, const char* first_column,
                                const std::vector<TableRow>& rows) {
    const auto& w = analysis->windows[static_cast<std::size_t>(range)];
    const double whole = value_of(w.total, tokens);
    auto header = section_header(header_id, y, label(title));
    std::wstring spoken = header.text;
    y += 36;
    page.captions.push_back({{kLeft, y, 200, 20}, label(first_column), true});
    page.captions.push_back(right_caption({kNumbersRight - 120, y, 120, 20}, label("detailsTokens"), true));
    page.captions.push_back(right_caption({kCostRight - 80, y, 80, 20}, label("groupCost"), true));
    page.captions.push_back(right_caption({kShareRight - 64, y, 64, 20}, label("detailsColShare"), true));
    y += 24;
    const std::size_t shown = std::min<std::size_t>(rows.size(), kTableRows);
    bool any_partial = false;
    for (std::size_t i = 0; i < shown; ++i) {
        const auto& row = rows[i];
        // The name stops before the dots and the sessions.
        page.captions.push_back({{kLeft, y, kNumbersRight - kLeft - 200, kTableRow}, row.name, row.name_muted});
        int dot = kNumbersRight - 190;
        for (int s = 0; s < burndot::kSourceCount; ++s) {
            if (!(row.source_mask & (1 << s))) continue;
            layout.marks.push_back({{dot, y + 8, 8, 8}, burndot::source_role(static_cast<burndot::Source>(s))});
            dot += 12;
        }
        if (!row.middle.empty())
            page.captions.push_back(right_caption({kNumbersRight - 196, y, 100, kTableRow}, row.middle, true));
        const auto t =
            right_caption({kNumbersRight - 90, y, 90, kTableRow}, widen(burndot::compact_count(row.usage.tokens)));
        auto c = right_caption({kCostRight - 80, y, 80, kTableRow}, row.usage.unpriced && row.usage.cost == 0
                                                                        ? label("noPrice")
                                                                        : widen(money_short(row.usage.cost)));
        if (row.usage.unpriced) c.role = Role::Warning;
        // A cost with some unpriced tokens in it is a lower bound: the note under the table says so, and a
        // screen reader hears it with the row.
        const bool partial = row.usage.unpriced && row.usage.cost != 0;
        any_partial = any_partial || partial;
        const auto s = right_caption({kShareRight - 64, y, 64, kTableRow},
                                     share_text(whole > 0 ? value_of(row.usage, tokens) / whole : -1), true);
        page.captions.push_back(t);
        page.captions.push_back(c);
        page.captions.push_back(s);
        spoken += L"; " + row.name + L" " + c.text + (partial ? L" (" + label("detailsPartialCost") + L")" : L"") +
                  L" " + t.text + L" " + s.text;
        y += kTableRow;
    }
    if (rows.size() > shown) {
        page.captions.push_back({{kLeft, y, 240, kTableRow},
                                 fill(label("moreModels"), L"{n}", std::to_wstring(rows.size() - shown)),
                                 true});
        y += kTableRow;
    }
    if (any_partial) {
        kit::Caption note{{kLeft, y + 4, kRight - kLeft, 20}, label("detailsPartialNote")};
        note.role = Role::Warning;
        page.captions.push_back(note);
        y += 26;
    }
    header.name = spoken;
    page.controls.push_back(std::move(header));
    y += 12;
}

void DetailsWindow::build_models(int& y) {
    auto models = analysis->windows[static_cast<std::size_t>(range)].models;
    if (models.empty()) return;
    // Cost first comes from the analysis; with tokens shown, the most tokens first.
    if (tokens)
        std::stable_sort(models.begin(), models.end(), [](const burndot::ModelUsage& a, const burndot::ModelUsage& b) {
            return a.usage.tokens > b.usage.tokens;
        });
    std::vector<TableRow> rows;
    for (const auto& model : models) rows.push_back({widen(model.model), false, {}, model.source_mask, model.usage});
    build_table(y, kModelsHeader, "models", "detailsColModel", rows);
}

void DetailsWindow::build_projects(int& y) {
    auto projects = analysis->windows[static_cast<std::size_t>(range)].projects;
    if (projects.empty()) return;
    if (tokens)
        std::stable_sort(projects.begin(), projects.end(),
                         [](const burndot::ProjectUsage& a, const burndot::ProjectUsage& b) {
                             if (a.label.empty() != b.label.empty()) return b.label.empty();
                             return a.usage.tokens > b.usage.tokens;
                         });
    std::vector<TableRow> rows;
    for (const auto& project : projects) {
        TableRow row;
        row.name_muted = project.label.empty();
        row.name = row.name_muted ? label("detailsNoProject") : widen(project.label);
        if (project.sessions > 0)
            row.middle = fill(label(project.sessions == 1 ? "detailsSessionsOne" : "detailsSessions"), L"{n}",
                              std::to_wstring(project.sessions));
        row.usage = project.usage;
        rows.push_back(std::move(row));
    }
    build_table(y, kProjectsHeader, "detailsProjects", "detailsColProject", rows);
}

void DetailsWindow::build_cost(int& y) {
    const auto& split = analysis->windows[static_cast<std::size_t>(range)].split;
    auto header = section_header(kCostHeader, y, label("detailsCostCache"));
    std::wstring spoken = header.text;
    y += 36;
    struct Part {
        const char* key;
        std::int64_t tokens;
        double cost;
        bool has_tokens;  // false: a logged cost, which says nothing about its tokens
    };
    const Part parts[] = {{"detailsInput", split.input_tokens, split.input_cost, true},
                          {"detailsOutput", split.output_tokens, split.output_cost, true},
                          {"cacheWrite", split.cache_write_tokens, split.cache_write_cost, true},
                          {"cacheRead", split.cache_read_tokens, split.cache_read_cost, true},
                          {"detailsLogged", 0, split.logged_cost, false}};
    double whole = 0;
    for (const auto& part : parts) whole += tokens ? static_cast<double>(part.tokens) : part.cost;
    constexpr int kBarLeft = kLeft + 128, kBarWidth = 160;
    for (const auto& part : parts) {
        if (!part.has_tokens && (tokens || part.cost == 0)) continue;
        if (part.has_tokens && part.tokens == 0 && part.cost == 0) continue;  // e.g. no cache writes
        // A logged cost is a share of the money, not a kind of token: a gap sets it apart from the token rows.
        if (!part.has_tokens) y += 8;
        const double value = tokens ? static_cast<double>(part.tokens) : part.cost;
        const double share = whole > 0 ? value / whole : 0;
        page.captions.push_back({{kLeft, y, 124, kTableRow}, label(part.key)});
        layout.marks.push_back({{kBarLeft, y + 9, kBarWidth, 6}, Role::Border});
        const int filled = static_cast<int>(std::lround(share * kBarWidth));
        if (filled > 0) layout.marks.push_back({{kBarLeft, y + 9, filled, 6}, Role::Accent});
        const auto t = right_caption({kNumbersRight - 90, y, 90, kTableRow},
                                     part.has_tokens ? widen(burndot::compact_count(part.tokens)) : std::wstring());
        const auto c = right_caption({kCostRight - 80, y, 80, kTableRow}, widen(money_short(part.cost)));
        const auto s = right_caption({kShareRight - 64, y, 64, kTableRow}, share_text(whole > 0 ? share : -1), true);
        page.captions.push_back(t);
        page.captions.push_back(c);
        page.captions.push_back(s);
        spoken += L"; " + label(part.key) + L" " + c.text + L" " + t.text + L" " + s.text;
        y += kTableRow;
    }
    y += 6;
    if (const auto rate = split.cache_hit_rate()) {
        const std::wstring line = fill(label("detailsHitRate"), L"{p}", share_text(*rate));
        page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, line});
        spoken += L"; " + line;
        y += 22;
    }
    if (split.cache_saving() >= 0.005) {
        const std::wstring line = fill(label("detailsSaving"), L"{c}", widen(money_short(split.cache_saving())));
        page.captions.push_back({{kLeft, y, kRight - kLeft, 20}, line, true});
        spoken += L"; " + line;
        y += 22;
    }
    header.name = spoken;
    page.controls.push_back(std::move(header));
    y += 12;
}

void DetailsWindow::build_limits(int& y) {
    if (!scan) return;
    // Only the limits whose switch is on in Settings (#344).
    const auto shown = [&](const burndot::SourceSpec& spec) {
        return scan->weekly_limits[burndot::source_index(spec.id)].has_value() &&
               burndot::weekly_limit_shown(*settings, spec.id);
    };
    bool any = false;
    for (const auto& spec : burndot::source_registry()) any = any || shown(spec);
    if (!any) return;
    const std::string& language = settings->language;
    auto header = section_header(kLimitsHeader, y, label("detailsLimits"));
    std::wstring spoken = header.text;
    y += 36;
    constexpr int kTextLeft = kLeft + 164;
    for (const auto& spec : burndot::source_registry()) {
        if (!shown(spec)) continue;
        const auto& limit = scan->weekly_limits[burndot::source_index(spec.id)];
        const std::wstring name = label(spec.label_key);
        const std::wstring status = widen(burndot::weekly_limit_text(*limit, now_ms, language));
        page.captions.push_back({{kLeft, y, kTextLeft - kLeft - 8, kTableRow}, name});
        page.captions.push_back({{kTextLeft, y, kRight - kTextLeft, kTableRow}, status});
        const auto forecast = burndot::forecast_limit(*limit, now_ms);
        const bool reset_passed = limit->resets_at_ms > 0 && now_ms >= limit->resets_at_ms;
        // At this pace it runs out before the reset (and has not yet).
        const bool short_of_reset = forecast.known && forecast.runs_out_ms > now_ms;
        // The share used, as a bar under the name.
        const double used = reset_passed ? 0 : std::clamp(limit->used_percent, 0.0, 100.0);
        constexpr int kBarWidth = 140;
        layout.marks.push_back({{kLeft, y + kTableRow + 9, kBarWidth, 6}, Role::Border});
        const int filled = static_cast<int>(std::lround(used / 100.0 * kBarWidth));
        if (filled > 0)
            layout.marks.push_back(
                {{kLeft, y + kTableRow + 9, filled, 6}, short_of_reset ? Role::Warning : Role::Accent});
        std::wstring pace;
        if (short_of_reset)
            pace = fill(label("detailsRunsOut"), L"{t}",
                        widen(burndot::duration_text(forecast.runs_out_ms - now_ms, language)));
        else if (forecast.known && forecast.runs_out_ms == 0)
            pace = fill(label("detailsPace"), L"{p}", std::to_wstring(std::llround(forecast.projected_percent)) + L"%");
        else if (!forecast.known && !reset_passed && limit->resets_at_ms > 0 && limit->window_minutes > 0)
            pace = label("detailsTooEarly");
        if (!pace.empty()) {
            kit::Caption line{{kTextLeft, y + kTableRow, kRight - kTextLeft, kTableRow}, pace, !short_of_reset};
            if (short_of_reset) line.role = Role::Warning;
            page.captions.push_back(line);
            spoken += L"; " + name + L" " + status + L" " + pace;
        } else {
            spoken += L"; " + name + L" " + status;
        }
        y += kTableRow * 2 + 4;
    }
    header.name = spoken;
    page.controls.push_back(std::move(header));
    y += 8;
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
    // The chart's own text: the scale, the day under the mouse and the dates. In the pixel style the small
    // text role is a smaller glyph set that hardly grows with the scale (#275), so the labels take the body
    // role like the window's other small lines; the smooth style keeps the small font.
    IDWriteTextFormat* label_font = c.pixel_text() ? fonts.kit.body : fonts.kit.detail;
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
    c.aligned(highest > 0 ? amount(highest, tokens) : std::wstring(), label_font,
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
        c.aligned(widen(ymd_text(day.ymd)) + L"  " + amount(total, tokens), label_font,
                  D2D1::RectF(split, top, static_cast<float>(chart.right()), plot_top - 2), Role::Ink,
                  DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    // The first, middle and last day under the bars.
    const D2D1_RECT_F dates =
        D2D1::RectF(static_cast<float>(chart.x), plot_bottom + 4, static_cast<float>(chart.right()), plot_bottom + 20);
    c.aligned(short_date(analysis->days[static_cast<std::size_t>(first)].ymd), label_font, dates, Role::InkMuted,
              DWRITE_TEXT_ALIGNMENT_LEADING);
    if (n > 7) {
        // Centred under its own bar.
        const float mid = static_cast<float>(chart.x) + slot * (static_cast<float>(n / 2) + 0.5f);
        c.aligned(short_date(analysis->days[static_cast<std::size_t>(first + n / 2)].ymd), label_font,
                  D2D1::RectF(mid - 40, dates.top, mid + 40, dates.bottom), Role::InkMuted,
                  DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    c.aligned(short_date(analysis->days.back().ymd), label_font, dates, Role::InkMuted, DWRITE_TEXT_ALIGNMENT_TRAILING);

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
    for (const auto& mark : layout.marks) {
        D2D1_RECT_F r = rf(mark.rect);
        r.top -= off;
        r.bottom -= off;
        c.fill(r, mark.role);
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

void DetailsWindow::preview(const burndot::Settings& data, const burndot::Analysis& usage,
                            const burndot::ScanStats& stats, std::int64_t now, int window_index, bool show_tokens,
                            int hover, PreviewScroll scroll) {
    settings = &data;
    analysis = &usage;
    scan = &stats;
    now_ms = now;
    range = window_index;
    tokens = show_tokens;
    page = {};
    build();
    hover_day = hover;
    if (scroll == PreviewScroll::End) page.scroll.scroll_by(page.scroll.maximum());
    if (scroll == PreviewScroll::Models)
        if (const auto* models = page.find(kModelsHeader)) page.scroll.scroll_by(models->rect.y - page.viewport.y - 8);
}

}  // namespace ui
