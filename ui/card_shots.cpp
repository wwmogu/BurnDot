// Renders the card and the ball off-screen to PNG files, from fixed synthetic inputs.
//
// The pictures are review material: the before and after screenshots for a pull request that changes
// ui/. They go through the same painters as burndot.exe (ui::paint_card and ui::BallWindow::paint),
// into a WIC bitmap instead of a layered window. Nothing is compared against a baseline here.
//
// Usage: burndot_card_shots [output folder]   (default: card-shots in the current folder)
// With the BITE skin each scene is drawn in English and Chinese at 100% and 150% scale, in the dark and
// the light palette whatever the Windows app mode is, as <scene>-<language>-<percent>-<dark|light>-card.png
// and <scene>-<language>-<percent>-<dark|light>-ball.png. A small set of scenes (kExtraScaleScenes) is also
// drawn at 125%, 175% and 200%, to review pixel snapping at fractional and high scales. Other skins add their id
// after the percent (many-rows-en-100-pixel-dark-card.png) and draw every scene in both languages at all five
// scales, because the pixel style's text is set per scale and language; for each of their cards the text it
// drew is listed in audit/<stem>-card.txt (write_audit), to check its layout.
// Card and ball scenes: many-rows (the cost face), no-usage, empty (no logs), loading (first scan),
// failed, row-expanded (Claude's row open), inactive (two sources without usage, folded),
// inactive-open (the same, listed), more-period (Last 30 days picked from More),
// tiny-share (a source under 1%), unpriced (a model without a price, and skipped logs), weekly-limit
// (only Codex, open, with its weekly limit), long (the longest labels and notices, DeepSeek expanded and
// the inactive sources listed) and compact (a
// short screen: the rows scroll), stable-today and stable-empty-today (Today keeping this week's height).
// Each card keeps its unexpanded height, as the app does, so an open row scrolls the rows.
// inactive-open draws the keyboard focus ring on the
// control they show, and row-expanded the chart's tip for the day under the mouse. periods-today-week,
// periods-week-month, periods-month-more, rows-hover-focus, inactive-hover-focus, compact-hover-focus and
// header-hover-focus each show a hover ring next to a focus ring on a neighbouring control. Ball-only
// scenes, which have no card picture: tokens (the tokens face), long-cost, huge-cost (too long for the
// pixel style's glyphs), attention, refreshing, pace-above, pace-near and pace-below (today
// against the usual pace on the cost face; pace-above-tokens and so on on the tokens face), docked-left,
// docked-right, docked-top,
// docked-right-failed, docked-right-loading and docked-right-empty. A docked ball is parked half outside that screen
// edge; its picture is the whole 64 DIP window, of which only the half away from the edge is on screen. Windows high
// contrast mode changes the colours, exactly as it does in the app.
// Last, a few scenes are drawn with the example skin file (docs/examples/skins/pixel/skin.json) loaded through the
// local skin store, and the run fails unless each picture is byte-identical to the built-in Pixel one (see
// example_skin_pass). Then the Settings control kit draws a sample page (see kit_pass), and the Settings
// window draws each of its pages (see settings_pass), and the Details window its views (see details_pass).

#include "ball_window.hpp"
#include "brush_cache.hpp"
#include "control_kit.hpp"
#include "details_window.hpp"
#include "draw.hpp"
#include "panel_paint.hpp"
#include "settings_window.hpp"
#include "text_formats.hpp"
#include "theme.hpp"
#include "ui_strings.hpp"
#include "utf.hpp"
#include "burndot/analysis.hpp"
#include "burndot/panel_layout.hpp"
#include "burndot/panel_model.hpp"
#include "burndot/pricing.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/settings.hpp"
#include "burndot/skin_store.hpp"
#include "burndot/source.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>

namespace {

template <class T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() {
        if (p) p->Release();
    }
    T** put() { return &p; }
    T* operator->() const { return p; }
};

struct Scene {
    const char* name;
    burndot::PanelModelInput input;
    bool loading = false;
    bool failed = false;
    bool chart = false;      // The 14-day chart has bars only where the scene has usage.
    int expanded = -1;       // The open source row, an index into PanelModel::rows.
    bool inactive_open = false;
    burndot::PanelPeriod period = burndot::PanelPeriod::ThisWeek;
    const char* cost_mode = "auto";
    int avail_dip = 900;     // The card height the screen allows.
    int focus = 0;           // The control with the keyboard focus ring (a PanelHit id), or 0.
    int hover = 0;           // The control under the mouse, or 0.
    bool ball_only = false;  // Draw only the ball.
    bool tucked = false;     // The ball is half hidden at `edge`.
    burndot::ScreenEdge edge = burndot::ScreenEdge::Right;
    // The height the card keeps across periods: this scene's own natural height (as the app measures it
    // over Today, Week and Month) when null, else the natural height of the scene named here.
    const char* height_of = nullptr;
};

burndot::AgentUsage agent(burndot::Source source, std::vector<std::pair<const char*, std::int64_t>> models,
                          double cost_per_million, bool estimated = false) {
    burndot::AgentUsage row;
    row.source = source;
    for (const auto& [name, tokens] : models) {
        burndot::ModelBreakdown line;
        line.model_name = name;
        line.input_tokens = tokens / 4;
        line.cache_read_tokens = tokens - tokens / 4;
        line.cost = static_cast<double>(tokens) * cost_per_million / 1e6;
        line.estimated_pricing = estimated;
        row.input_tokens += line.input_tokens;
        row.cache_read_tokens += line.cache_read_tokens;
        row.total_tokens += tokens;
        row.cost += line.cost;
        row.models_used.push_back(name);
        row.model_breakdowns.push_back(line);
    }
    return row;
}

burndot::SummaryBucket bucket(std::vector<burndot::AgentUsage> agents) {
    burndot::SummaryBucket out;
    for (const auto& a : agents) {
        out.total.total_tokens += a.total_tokens;
        out.total.input_tokens += a.input_tokens;
        out.total.cache_read_tokens += a.cache_read_tokens;
        out.total.cost += a.cost;
    }
    out.agents = std::move(agents);
    return out;
}

// Seven earlier days with the same usage by this time of day, and today at `ratio` times that.
burndot::PaceHistory pace_history(double ratio) {
    burndot::PaceHistory history;
    history.valid = true;
    const auto claude = static_cast<std::size_t>(burndot::Source::Claude);
    for (int i = 0; i < 7; ++i) {
        auto& slice = history.previous[static_cast<std::size_t>(i)].sources[claude];
        slice.used = true;
        slice.tokens = 2'000'000;
        slice.cost = 2.0;
    }
    auto& today = history.today.sources[claude];
    today.used = true;
    today.tokens = static_cast<std::int64_t>(2'000'000 * ratio);
    today.cost = 2.0 * ratio;
    return history;
}

void set_status(burndot::PanelModelInput& input, burndot::SourceStatus status) {
    for (int i = 0; i < burndot::kSourceCount; ++i) input.scan.sources[i].status = status;
}

std::vector<Scene> scenes() {
    using burndot::Source;
    burndot::PanelModelInput base;
    base.have_update = true;
    base.range_begin = "2026-11-30";
    base.range_end = "2026-12-06";
    set_status(base, burndot::SourceStatus::Ok);

    std::vector<Scene> out;

    Scene many{"many-rows", base};
    many.input.viewed = bucket({
        agent(Source::Claude, {{"claude-sonnet-4-5", 18'400'000}, {"claude-haiku-4-5", 2'100'000}}, 1.1),
        agent(Source::Codex, {{"gpt-5-codex", 9'750'000}}, 0.9),
        agent(Source::Grok, {{"grok-code-fast-1", 3'200'000}}, 0.2),
        agent(Source::Pi, {{"example-model", 640'000}}, 0.5),
        agent(Source::Dsh, {{"deepseek-chat", 5'300'000}}, 0.3, true),
    });
    many.input.today = bucket({agent(Source::Claude, {{"claude-sonnet-4-5", 2'600'000}}, 1.1)});
    many.input.week = many.input.viewed;
    many.chart = true;
    out.push_back(many);

    // Usage today and this week, but none in the range being viewed.
    Scene quiet{"no-usage", base};
    quiet.input.today = many.input.today;
    quiet.input.week = many.input.week;
    quiet.input.viewed = bucket({});
    out.push_back(quiet);

    Scene empty{"empty", base};
    empty.input.today = empty.input.week = empty.input.viewed = bucket({});
    set_status(empty.input, burndot::SourceStatus::NoLogs);
    empty.input.scan.sources[static_cast<int>(Source::Pi)].status = burndot::SourceStatus::FolderMissing;
    out.push_back(empty);

    Scene loading{"loading", base};
    loading.input.have_update = false;
    loading.input.loading = true;
    loading.input.progress_done = 48;
    loading.input.progress_total = 120;
    loading.loading = true;
    out.push_back(loading);

    // A scan that threw keeps the numbers of the last good scan, as the app does. Its summary has no
    // error text of its own; that only comes from a report error or a worker that could not start.
    Scene failed{"failed", many.input};
    failed.input.scan_failed = true;
    failed.input.scan.failed = true;
    failed.failed = true;
    failed.chart = true;
    out.push_back(failed);

    Scene row_open{"row-expanded", many.input};
    row_open.chart = true;
    row_open.expanded = 0;
    row_open.hover = static_cast<int>(burndot::PanelHit::BarBase) + 12;  // the chart's day tip
    out.push_back(row_open);

    // Grok and Pi have no usage in the period.
    Scene inactive{"inactive", base};
    inactive.input.viewed = bucket({
        agent(Source::Claude, {{"claude-sonnet-4-5", 18'400'000}, {"claude-haiku-4-5", 2'100'000}}, 1.1),
        agent(Source::Codex, {{"gpt-5-codex", 9'750'000}}, 0.9),
        agent(Source::Dsh, {{"deepseek-chat", 5'300'000}}, 0.3, true),
    });
    inactive.input.today = many.input.today;
    inactive.input.week = inactive.input.viewed;
    inactive.chart = true;
    out.push_back(inactive);
    Scene inactive_open{"inactive-open", inactive.input};
    inactive_open.chart = true;
    inactive_open.inactive_open = true;
    inactive_open.focus = static_cast<int>(burndot::PanelHit::Inactive);
    out.push_back(inactive_open);

    Scene more{"more-period", many.input};
    more.input.range_begin = "2026-11-07";
    more.chart = true;
    more.period = burndot::PanelPeriod::Last30;
    out.push_back(more);

    // Pi's 90,000 tokens are 0.2% of the total.
    Scene tiny{"tiny-share", base};
    tiny.input.viewed = bucket({
        agent(Source::Claude, {{"claude-sonnet-4-5", 30'000'000}}, 1.1),
        agent(Source::Codex, {{"gpt-5-codex", 9'750'000}}, 0.9),
        agent(Source::Grok, {{"grok-code-fast-1", 3'200'000}}, 0.2),
        agent(Source::Pi, {{"example-model", 90'000}}, 0.5),
        agent(Source::Dsh, {{"deepseek-chat", 5'300'000}}, 0.3, true),
    });
    tiny.input.today = many.input.today;
    tiny.input.week = tiny.input.viewed;
    tiny.chart = true;
    out.push_back(tiny);

    // Codex used a model with no price, and some logs were skipped. Codex's row is open.
    Scene unpriced_card{"unpriced", many.input};
    {
        auto codex = agent(Source::Codex, {{"gpt-5-codex", 9'750'000}, {"example-new-model", 400'000}}, 0.9);
        codex.cost -= codex.model_breakdowns[1].cost;
        codex.model_breakdowns[1].cost = 0;
        codex.model_breakdowns[1].missing_pricing = true;
        unpriced_card.input.viewed.agents[1] = codex;
        burndot::Warning skipped;
        skipped.kind = burndot::WarningKind::Skipped;
        skipped.message = "example";
        for (int i = 0; i < 4; ++i) unpriced_card.input.warnings.push_back(skipped);
    }
    unpriced_card.chart = true;
    unpriced_card.expanded = 1;
    out.push_back(unpriced_card);

    // Only Codex has usage, its row is open and shows the weekly limit (#230). The card keeps the height of
    // many-rows, so the open row fits without scrolling. The row writes the countdown at paint time, so the
    // snapshot is set relative to now: "41% used, resets in 2d 5h, as of 3h 0m ago".
    Scene weekly_card{"weekly-limit", base};
    {
        weekly_card.input.viewed = bucket({agent(Source::Codex, {{"gpt-5-codex", 9'750'000}}, 0.9)});
        weekly_card.input.today = many.input.today;
        weekly_card.input.week = weekly_card.input.viewed;
        const std::int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::system_clock::now().time_since_epoch())
                                     .count();
        burndot::LimitSnapshot weekly;
        weekly.observed_ms = now - 3 * 3600000LL - 30000;
        weekly.used_percent = 41;
        weekly.window_minutes = 10080;
        weekly.resets_at_ms = now + (2 * 24 + 5) * 3600000LL + 30000;
        weekly_card.input.scan.weekly_limits[burndot::source_index(burndot::Source::Codex)] = weekly;
    }
    weekly_card.chart = true;
    weekly_card.expanded = 1;
    weekly_card.height_of = "many-rows";
    out.push_back(weekly_card);

    // Everything long at once: a custom range, Logged only, a partial log, an unpriced model, DeepSeek
    // open with more models than fit, and the inactive sources listed.
    Scene long_card{"long", base};
    {
        auto claude = agent(Source::Claude, {{"claude-sonnet-4-5", 18'400'000}}, 1.1);
        auto dsh = agent(Source::Dsh,
                         {{"deepseek-chat", 5'300'000},
                          {"deepseek-reasoner", 1'200'000},
                          {"deepseek-v4-flash", 800'000},
                          {"deepseek-v4-pro", 300'000},
                          {"example-dsh-model", 90'000}},
                         0.3, true);
        dsh.model_breakdowns[4].missing_pricing = true;
        long_card.input.viewed = bucket({claude, dsh});
        burndot::Warning partial;
        partial.kind = burndot::WarningKind::Partial;
        partial.source = Source::Dsh;
        partial.source_set = true;
        partial.message = "example";
        long_card.input.warnings.push_back(partial);
        long_card.input.scan.sources[static_cast<int>(Source::Pi)].status = burndot::SourceStatus::FolderMissing;
        long_card.input.scan.sources[static_cast<int>(Source::Grok)].status = burndot::SourceStatus::NoLogs;
    }
    long_card.input.today = many.input.today;
    long_card.input.week = long_card.input.viewed;
    long_card.input.range_begin = "2025-12-07";
    long_card.chart = true;
    long_card.expanded = 4;
    long_card.inactive_open = true;
    long_card.period = burndot::PanelPeriod::Custom;
    long_card.cost_mode = "display";
    out.push_back(long_card);

    // A short screen: the chart goes and the rows scroll.
    Scene compact{"compact", inactive.input};
    compact.chart = true;
    compact.expanded = 0;
    compact.inactive_open = true;
    compact.avail_dip = 420;
    out.push_back(compact);

    // Today is shorter than this week (many-rows) and keeps the week's height: space under the rows,
    // the tabs and the footer where they were. (row-expanded shows an open row scrolling the rows.)
    Scene stable_today{"stable-today", many.input};
    stable_today.input.viewed = many.input.today;
    stable_today.period = burndot::PanelPeriod::Today;
    stable_today.chart = true;
    stable_today.height_of = "many-rows";
    out.push_back(stable_today);
    Scene stable_empty{"stable-empty-today", quiet.input};
    stable_empty.period = burndot::PanelPeriod::Today;
    stable_empty.height_of = "many-rows";
    out.push_back(stable_empty);
    // Hover and focus on neighbours at once: one control under the mouse while the next one has the
    // keyboard focus. The three period scenes cover every adjacent pair of segments.
    using Hit = burndot::PanelHit;
    const auto pair_scene = [&](const char* name, const Scene& from, Hit hover, Hit focus) {
        Scene scene = from;
        scene.name = name;
        scene.hover = static_cast<int>(hover);
        scene.focus = static_cast<int>(focus);
        out.push_back(scene);
    };
    pair_scene("periods-today-week", many, Hit::RangeToday, Hit::RangeWeek);
    pair_scene("periods-week-month", many, Hit::RangeMonth, Hit::RangeWeek);
    pair_scene("periods-month-more", more, Hit::RangeMore, Hit::RangeMonth);
    pair_scene("header-hover-focus", many, Hit::Refresh, Hit::Settings);
    Scene rows_open = many;
    rows_open.expanded = 0;
    pair_scene("rows-hover-focus", rows_open, Hit::RowBase, static_cast<Hit>(static_cast<int>(Hit::RowBase) + 1));
    pair_scene("inactive-hover-focus", inactive_open, static_cast<Hit>(static_cast<int>(Hit::RowBase) + 4),
               Hit::Inactive);
    // The rows scroll; the Codex row is under the mouse and the scroll bar (action 64) has the focus.
    pair_scene("compact-hover-focus", compact, static_cast<Hit>(static_cast<int>(Hit::RowBase) + 1),
               static_cast<Hit>(64));

    Scene tokens{"tokens", many.input};
    tokens.input.face = burndot::BallFace::TodayTokens;
    tokens.ball_only = true;
    out.push_back(tokens);

    // A long value is drawn smaller rather than cut.
    Scene long_cost{"long-cost", many.input};
    long_cost.input.today = bucket({agent(Source::Claude, {{"claude-sonnet-4-5", 908'000'000}}, 1.1)});
    long_cost.ball_only = true;
    out.push_back(long_cost);

    // A value too long for pixel glyphs even at 1 px cells (≈$100000B): the pixel style draws it in the
    // system font, as the smooth style does.
    Scene huge_cost{"huge-cost", many.input};
    huge_cost.input.today = bucket({agent(Source::Claude, {{"claude-sonnet-4-5", 1'000'000'000}}, 1e11)});
    huge_cost.ball_only = true;
    out.push_back(huge_cost);

    // A model with no price used today.
    Scene attention{"attention", many.input};
    auto unpriced = agent(Source::Codex, {{"example-new-model", 400'000}}, 0);
    unpriced.model_breakdowns[0].missing_pricing = true;
    attention.input.today = bucket({agent(Source::Claude, {{"claude-sonnet-4-5", 2'600'000}}, 1.1), unpriced});
    attention.ball_only = true;
    out.push_back(attention);

    // Today against the usual pace by this time of day, on the cost face and on the tokens face.
    struct PaceScene {
        const char* name;
        double ratio;
        bool tokens_face;
    };
    for (const PaceScene& item :
         {PaceScene{"pace-above", 1.6, false}, PaceScene{"pace-near", 1.0, false}, PaceScene{"pace-below", 0.4, false},
          PaceScene{"pace-above-tokens", 1.6, true}, PaceScene{"pace-near-tokens", 1.0, true},
          PaceScene{"pace-below-tokens", 0.4, true}}) {
        Scene pace{item.name, many.input};
        pace.input.pace = pace_history(item.ratio);
        if (item.tokens_face) pace.input.face = burndot::BallFace::TodayTokens;
        pace.ball_only = true;
        out.push_back(pace);
    }

    // A scan after the first one keeps the numbers and shows its progress.
    Scene refreshing{"refreshing", many.input};
    refreshing.input.loading = true;
    refreshing.input.progress_done = 48;
    refreshing.input.progress_total = 120;
    refreshing.ball_only = true;
    out.push_back(refreshing);

    for (const auto& [name, edge] :
         {std::pair{"docked-left", burndot::ScreenEdge::Left}, std::pair{"docked-right", burndot::ScreenEdge::Right},
          std::pair{"docked-top", burndot::ScreenEdge::Top}}) {
        Scene docked{name, many.input};
        docked.ball_only = docked.tucked = true;
        docked.edge = edge;
        out.push_back(docked);
    }
    for (const auto& [name, input] :
         {std::pair{"docked-right-failed", failed.input}, std::pair{"docked-right-loading", loading.input},
          std::pair{"docked-right-empty", empty.input}}) {
        Scene docked{name, input};
        docked.ball_only = docked.tucked = true;
        out.push_back(docked);
    }
    return out;
}

std::vector<burndot::DayPoint> recent_days(bool usage) {
    std::vector<burndot::DayPoint> days;
    for (int i = 0; i < 14; ++i) {
        char date[16];
        std::snprintf(date, sizeof(date), "2026-%02d-%02d", i < 7 ? 11 : 12, i < 7 ? 23 + i : i - 6);
        const double cost = usage ? 2.0 + static_cast<double>((i * 37) % 11) : 0.0;
        days.push_back({date, cost, static_cast<std::int64_t>(cost * 900'000)});
    }
    return days;
}

// The scenes whose cards other skins also draw at 150% and in Chinese: the cost face with every source,
// an open row with the chart's tip, notices and the no-price chip, the longest labels,
// the inactive list open, the More period with its hover and focus rings, scrolling rows
// with their scroll bar, and the header's icon buttons with their hover and focus rings.
bool review_scene(std::string_view name) {
    for (const char* review : {"many-rows", "row-expanded", "unpriced", "weekly-limit", "long", "inactive-open",
                               "periods-month-more", "compact-hover-focus", "header-hover-focus"})
        if (name == review) return true;
    return false;
}

// The scenes also drawn at 125%, 175% and 200%, in both skins and both palettes, to review how the
// drawing snaps to device pixels at fractional and high scales. Every scene is drawn in English; `zh` adds
// the card in Chinese. Balls: the cost face, the tokens face, a scan, a failed scan, a tucked ball and the
// Attention dot. Cards: rows, chips, the chart, notices and an open row (unpriced), the chart's day tip
// (row-expanded), hover and focus rings on rows (rows-hover-focus), scrolling rows with their scroll bar
// (compact-hover-focus) and hover and focus rings around the header's icon buttons (header-hover-focus).
struct ExtraScaleScene {
    const char* name;
    bool card;
    bool ball;
    bool zh;
};
// One scene per row, aligned by hand as a table.
// clang-format off
constexpr ExtraScaleScene kExtraScaleScenes[] = {
    // name                 card   ball   zh
    {"many-rows",           false, true,  false},
    {"tokens",              false, true,  false},
    {"refreshing",          false, true,  false},
    {"failed",              false, true,  false},
    {"docked-right",        false, true,  false},
    {"attention",           false, true,  false},
    {"unpriced",            true,  false, true},
    {"weekly-limit",        true,  false, true},
    {"row-expanded",        true,  false, false},
    {"rows-hover-focus",    true,  false, false},
    {"compact-hover-focus", true,  false, true},
    {"header-hover-focus",  true,  false, false},
};
// clang-format on
constexpr UINT kBaseDpis[] = {96u, 144u};          // 100% and 150%
constexpr UINT kExtraDpis[] = {120u, 168u, 192u};  // 125%, 175% and 200%

const ExtraScaleScene* extra_scale_scene(std::string_view name) {
    for (const auto& scene : kExtraScaleScenes)
        if (name == scene.name) return &scene;
    return nullptr;
}

// Matches prepare_card in app_card.cpp: the card keeps the tallest natural height of the periods.
burndot::PanelLayout card_layout(const burndot::PanelModel& model, const Scene& scene) {
    int fixed = burndot::layout_panel(model, -1, scene.avail_dip, scene.inactive_open).height;
    if (scene.height_of) {
        for (const auto& other : scenes()) {
            if (std::string_view(other.name) != scene.height_of) continue;
            const auto tall = burndot::build_panel_model(other.input);
            fixed = burndot::layout_panel(tall, -1, scene.avail_dip, other.inactive_open).height;
        }
    }
    fixed = burndot::stable_card_height({fixed}, scene.avail_dip);
    return burndot::layout_panel(model, scene.expanded, scene.avail_dip, scene.inactive_open, fixed);
}

struct Renderer {
    Com<ID2D1Factory> d2d;
    Com<IDWriteFactory> dwrite;
    Com<IWICImagingFactory> wic;
    ui::PixelText pixel_text;  // as the app's, shared by every picture

    bool init() {
        return SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.put())) &&
               SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                             reinterpret_cast<IUnknown**>(dwrite.put()))) &&
               SUCCEEDED(
                   CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put())));
    }

    // Draws `paint` into a transparent bitmap of the given DIP size and writes it as PNG.
    template <class Paint>
    bool shoot(const std::filesystem::path& file, int width_dip, int height_dip, UINT dpi, Paint&& paint) {
        const UINT width = static_cast<UINT>(MulDiv(width_dip, static_cast<int>(dpi), 96));
        const UINT height = static_cast<UINT>(MulDiv(height_dip, static_cast<int>(dpi), 96));
        Com<IWICBitmap> bitmap;
        if (FAILED(wic->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, bitmap.put())))
            return false;
        const auto props =
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                         D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                                         static_cast<float>(dpi), static_cast<float>(dpi));
        Com<ID2D1RenderTarget> target;
        if (FAILED(d2d->CreateWicBitmapRenderTarget(bitmap.p, &props, target.put()))) return false;
        target->BeginDraw();
        target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        target->Clear(D2D1::ColorF(0, 0, 0, 0));
        paint(*target.p);
        if (FAILED(target->EndDraw())) return false;
        return save_png(file, bitmap.p);
    }

    bool save_png(const std::filesystem::path& file, IWICBitmap* bitmap) {
        Com<IWICStream> stream;
        Com<IWICBitmapEncoder> encoder;
        Com<IWICBitmapFrameEncode> frame;
        if (FAILED(wic->CreateStream(stream.put())) ||
            FAILED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) ||
            FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) ||
            FAILED(encoder->Initialize(stream.p, WICBitmapEncoderNoCache)) ||
            FAILED(encoder->CreateNewFrame(frame.put(), nullptr)) || FAILED(frame->Initialize(nullptr)))
            return false;
        return SUCCEEDED(frame->WriteSource(bitmap, nullptr)) && SUCCEEDED(frame->Commit()) &&
               SUCCEEDED(encoder->Commit());
    }
};

// The pixel text a card drew, one line each: the filled pixels' box, the clip box (both x0 y0 x1 y1 in device
// pixels), the colour, a tab and the text, in audit/<stem>-card.txt, for a review script to find clipped,
// overlapping or crowded text.
void write_audit(const std::filesystem::path& out_dir, const std::string& stem,
                 const std::vector<ui::PixelText::Drawn>& drawn) {
    std::error_code error;
    std::filesystem::create_directories(out_dir / "audit", error);
    std::ofstream out(out_dir / "audit" / (stem + "-card.txt"), std::ios::binary);
    for (const auto& line : drawn) {
        char head[160];
        std::snprintf(head, sizeof(head), "%d %d %d %d %d %d %d %d %06x\t", line.ink.x0, line.ink.y0, line.ink.x1,
                      line.ink.y1, line.clip.x0, line.clip.y0, line.clip.x1, line.clip.y1, line.rgb);
        out << head << ui::narrow(line.text) << '\n';
    }
}

std::string file_bytes(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) return {};
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

// The example skin, docs/examples/skins/pixel/skin.json, read through the same store and parser as
// burndot.exe (docs/examples is laid out like a data folder), must draw exactly like the built-in Pixel
// skin. A few scenes are drawn with it, in English at 100% and 150% in both palettes, as
// <scene>-en-<percent>-example-pixel-<dark|light>-<card|ball>.png, and each picture is compared byte for
// byte with the built-in Pixel picture of the same scene written before. Returns the failures.
int example_skin_pass(Renderer& renderer, const std::filesystem::path& out_dir, int& written) {
    const auto loaded =
        burndot::load_local_skin(std::filesystem::path(BURNDOT_SOURCE_DIR) / "docs" / "examples", "pixel");
    if (!loaded.ok()) {
        std::fprintf(stderr, "the example skin did not load: %s\n",
                     burndot::skin_load_error_text("en", "pixel", loaded.error).c_str());
        return 1;
    }
    int failures = 0;
    ui::theme::use_skin(loaded.skin->skin);
    const char* language = "en";
    auto fonts = ui::create_text_formats(renderer.dwrite.p, ui::theme::family(false));
    for (const auto& scene : scenes()) {
        const std::string_view name = scene.name;
        if (name != "many-rows" && name != "row-expanded" && name != "unpriced" && name != "tokens") continue;
        // The same set-up, in the same order, as the Pixel pass in wmain.
        burndot::Settings settings;
        settings.language = language;
        settings.cost_mode = scene.cost_mode;
        const auto days = recent_days(scene.chart);
        auto model = burndot::build_panel_model(scene.input);
        model.ball_tucked = scene.tucked;
        model.ball_tucked_edge = scene.edge;
        const auto layout = card_layout(model, scene);
        ui::PanelWindow panel;
        panel.layout(layout);
        panel.input.focus = scene.focus;
        panel.input.hover = scene.hover;
        const std::wstring value = ui::ball_value_text(model);
        const std::wstring caption = ui::widen(ui::ui_string(language, model.ball_caption_key));
        const std::wstring age = L"12" + ui::widen(ui::ui_string(language, "secondsAgo"));
        for (const UINT dpi : kBaseDpis) {
            // Pixel draws every card at 100% and the review scenes' cards at 150%; every ball at both.
            const bool card = !scene.ball_only && (dpi == 96u || review_scene(scene.name));
            for (const bool light : {false, true}) {
                ui::theme::use_light(light);
                const std::string percent = std::to_string(dpi * 100 / 96);
                const std::string palette = light ? "-light" : "-dark";
                const std::string builtin = std::string(scene.name) + "-en-" + percent + "-pixel" + palette;
                const std::string example = std::string(scene.name) + "-en-" + percent + "-example-pixel" + palette;
                ui::BrushCache colors;
                const auto compare = [&](bool ok, const std::string& suffix) {
                    const auto mine = file_bytes(out_dir / (example + suffix));
                    if (ok && !mine.empty() && mine == file_bytes(out_dir / (builtin + suffix))) {
                        ++written;
                        return;
                    }
                    ++failures;
                    std::fprintf(stderr, "failed: %s%s %s\n", example.c_str(), suffix.c_str(),
                                 ok ? "differs from the built-in Pixel picture" : "could not be drawn");
                };
                if (card)
                    compare(renderer.shoot(out_dir / (example + "-card.png"), layout.width + 2 * ui::theme::shadow,
                                           layout.height + 2 * ui::theme::shadow, dpi,
                                           [&](ID2D1RenderTarget& target) {
                                               ui::CardScene shot{model,    layout,        days,
                                                                  settings, scene.period,  age,
                                                                  0,        scene.loading, scene.failed};
                                               ui::paint_card(target, renderer.dwrite.p, panel, colors, shot,
                                                              {{fonts.body, fonts.detail, fonts.tag},
                                                               fonts.title,
                                                               fonts.hero,
                                                               fonts.strong,
                                                               fonts.icon},
                                                              &renderer.pixel_text);
                                           }),
                            "-card.png");
                compare(renderer.shoot(out_dir / (example + "-ball.png"), ui::theme::ball_dip, ui::theme::ball_dip, dpi,
                                       [&](ID2D1RenderTarget& target) {
                                           ui::BallWindow::paint(target, model, fonts.ball, fonts.ball_caption, value,
                                                                 caption, renderer.pixel_text, false);
                                       }),
                        "-ball.png");
            }
        }
    }
    ui::release_text_formats(fonts);
    return failures;
}

// Pixel text made and released again and again, as the app does when its device resources are lost, must
// not hold on to GDI objects (a font or bitmap still selected into its DC is not deleted). Returns the
// failures.
int pixel_text_release_pass() {
    const auto cycle = [] {
        ui::PixelText text;
        for (const float scale : {1.f, 1.5f, 2.f})
            (void)text.prepare(L"\x4ECA\x5929 Today", burndot::PixelTextRole::Body, scale, true);
        text.release();
    };
    cycle();  // anything GDI keeps after the first use stays put
    const DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (int i = 0; i < 20; ++i) cycle();
    const DWORD after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    if (after <= before) return 0;
    std::fprintf(stderr, "failed: pixel text kept %lu GDI objects over 20 releases\n",
                 static_cast<unsigned long>(after - before));
    return 1;
}

// Pixel text whose face is missing (the font mapper substitutes another) is not ready, stays not ready on
// the next call, and a Chinese string then measures and draws with the smooth font while Latin keeps its
// pixel glyphs. Draws into a bitmap that is not saved. Returns the failures.
int pixel_text_missing_face_pass(Renderer& renderer) {
    int failures = 0;
    const auto fail = [&failures](const char* what) {
        std::fprintf(stderr, "failed: pixel text without its face: %s\n", what);
        ++failures;
    };
    ui::PixelText text(L"BurnDot Missing Face");
    if (text.ready()) fail("first probe is ready");
    if (text.ready()) fail("second probe is ready");
    if (!text.strikes().empty()) fail("strikes listed");
    Com<IWICBitmap> bitmap;
    Com<ID2D1RenderTarget> target;
    Com<IDWriteTextFormat> font;
    const auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        144.f, 144.f);
    if (FAILED(
            renderer.wic->CreateBitmap(240, 60, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, bitmap.put())) ||
        FAILED(renderer.d2d->CreateWicBitmapRenderTarget(bitmap.p, &props, target.put())) ||
        FAILED(renderer.dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                                 DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.f, L"en-us",
                                                 font.put()))) {
        fail("no render target");
        return failures;
    }
    const std::wstring_view chinese = L"\x4ECA\x5929 Today";
    target->BeginDraw();
    {
        ui::Canvas canvas(target.p, &text, true);
        if (text.width(*target.p, font.p, chinese, true)) fail("Chinese measured as pixel text");
        if (!text.width(*target.p, font.p, L"Today", true)) fail("Latin not measured as pixel text");
        if (canvas.measure(renderer.dwrite.p, font.p, chinese) <= 0) fail("smooth width of Chinese is zero");
        canvas.text(chinese, font.p, {0, 0, 160, 40}, ui::Role::Ink);
        if (text.ready()) fail("ready after drawing");
    }
    if (FAILED(target->EndDraw())) fail("drawing failed");
    text.release();
    return failures;
}

// ---- The Settings control kit (ui/control_kit.*) ----
//
// A sample Settings page with every control of the kit, drawn through the kit's own painter, as
// kit-<top|scrolled>-<language>-<percent>[-pixel]-<dark|light>.png at 100%, 150% and 200%. "top" shows the
// first rows with the keyboard focus on the language control and the mouse over the theme menu; "scrolled"
// is scrolled to the end with the focus on the Pixel tile (chosen with the Right arrow from BITE) and the
// mouse over the scroll bar. The page's accessible items (what Narrator reads) are written to
// kit-access-<language>.txt.

std::wstring kit_text(const char* language, const char* key) { return ui::widen(ui::ui_string(language, key)); }

// A swatch of a skin's palette for the sample tiles: its surface, a ball with its rim and an accent bar.
void skin_swatch(ID2D1RenderTarget& rt, D2D1_RECT_F r, const burndot::Skin& skin) {
    const auto& palette = ui::theme::light() ? skin.light : skin.dark;
    Com<ID2D1SolidColorBrush> brush;
    if (FAILED(rt.CreateSolidColorBrush(D2D1::ColorF(palette[burndot::SkinRole::Surface]), brush.put()))) return;
    rt.FillRectangle(r, brush.p);
    const float d = std::min(r.right - r.left, r.bottom - r.top) * 0.6f;
    const D2D1_POINT_2F center{r.left + (r.right - r.left) * 0.35f, (r.top + r.bottom) / 2};
    brush->SetColor(D2D1::ColorF(palette[burndot::SkinRole::BallRim]));
    rt.FillEllipse(D2D1::Ellipse(center, d / 2, d / 2), brush.p);
    brush->SetColor(D2D1::ColorF(palette[burndot::SkinRole::SurfaceRaised]));
    rt.FillEllipse(D2D1::Ellipse(center, d / 2 - 2, d / 2 - 2), brush.p);
    brush->SetColor(D2D1::ColorF(palette[burndot::SkinRole::Accent]));
    rt.FillRectangle({center.x + d / 2 + 8, center.y - 3, r.right - 8, center.y + 3}, brush.p);
}

constexpr int kKitWidth = 640, kKitHeight = 480;
enum KitId {
    kNavBase = 1,  // four pages
    kLanguage = 10,
    kTheme,
    kWeek,
    kOnTop,
    kHolidays,
    kOpacity,
    kTileBase = 20,  // three tiles
    kBrowse = 30,
    kPrices,
    kClose,
    kHeaderBase = 40,
};

ui::kit::Page kit_page(const char* language) {
    using burndot::KitKind;
    ui::kit::Page page;
    const auto add = [&](KitKind kind, int id, burndot::DipRect rect, std::wstring text) -> ui::kit::Control& {
        ui::kit::Control c;
        c.kind = kind;
        c.id = id;
        c.rect = rect;
        c.text = std::move(text);
        page.controls.push_back(std::move(c));
        return page.controls.back();
    };
    const auto caption = [&](burndot::DipRect rect, const char* key, bool muted = false) {
        page.captions.push_back({rect, kit_text(language, key), muted, true});
    };
    // The navigation list, fixed on the left.
    const char* pages[] = {"groupGeneral", "groupBall", "groupCost", "groupData"};
    for (int i = 0; i < 4; ++i) {
        auto& nav = add(KitKind::NavItem, kNavBase + i, {12, 16 + i * 36, 144, 32}, kit_text(language, pages[i]));
        nav.scrolls = false;
        nav.group = 1;
        nav.value = i == 0 ? 1 : 0;
    }
    page.viewport = {168, 0, kKitWidth - 168, kKitHeight - 56};
    const int x = 192, w = 424, field = x + 200, field_w = 224;
    int header = 0;
    add(KitKind::Header, kHeaderBase + header++, {x, 16, w, 28}, kit_text(language, "groupGeneral"));
    caption({x, 56, 190, 32}, "language");
    auto& lang = add(KitKind::Segmented, kLanguage, {field, 56, field_w, 32}, {});
    lang.name = kit_text(language, "language");
    lang.options = {kit_text(language, "english"), kit_text(language, "chinese")};
    lang.value = std::string_view(language) == "zh" ? 1 : 0;
    caption({x, 100, 190, 32}, "theme");
    auto& theme = add(KitKind::MenuButton, kTheme, {field, 100, field_w, 32}, {});
    theme.name = kit_text(language, "theme");
    theme.options = {kit_text(language, "themeSystem"), kit_text(language, "themeDark"),
                     kit_text(language, "themeLight")};
    caption({x, 144, 190, 32}, "weekStarts");
    auto& week = add(KitKind::Segmented, kWeek, {field, 144, field_w, 32}, {});
    week.name = kit_text(language, "weekStarts");
    week.options = {kit_text(language, "monday"), kit_text(language, "sunday")};
    add(KitKind::Header, kHeaderBase + header++, {x, 196, w, 28}, kit_text(language, "groupBall"));
    add(KitKind::Toggle, kOnTop, {x, 236, w, 32}, kit_text(language, "alwaysOnTop")).value = 1;
    add(KitKind::Toggle, kHolidays, {x, 276, w, 32}, kit_text(language, "excludeHolidays"));
    caption({x, 320, 190, 32}, "opacity");
    auto& opacity = add(KitKind::Slider, kOpacity, {field, 320, field_w, 32}, {});
    opacity.name = kit_text(language, "opacity");
    opacity.range = {40, 100, 5};
    opacity.value = 70;
    opacity.value_text = L"70 %";
    add(KitKind::Header, kHeaderBase + header++, {x, 372, w, 28}, kit_text(language, "skin"));
    const struct {
        const char* key;
        burndot::Skin skin;
    } tiles[] = {{"skinBite", burndot::builtin_skin()}, {"skinPixel", burndot::pixel_skin()}, {"skin", {}}};
    for (int i = 0; i < 3; ++i) {
        auto& tile = add(KitKind::Tile, kTileBase + i, {x + i * 146, 412, 132, 120}, kit_text(language, tiles[i].key));
        tile.group = 2;
        tile.value = i == 0 ? 1 : 0;
        if (i < 2) {
            const burndot::Skin skin = tiles[i].skin;
            tile.preview = [skin](ID2D1RenderTarget& rt, D2D1_RECT_F r) { skin_swatch(rt, r, skin); };
        } else {
            // A local skin that does not load: no preview, and the reason in the Error role.
            tile.text = L"retro";
            burndot::SkinLoadError error;
            error.store = burndot::SkinStoreError::NotFound;
            error.path = "skins/retro/skin.json";
            tile.note = ui::widen(burndot::skin_load_error_text(language, "retro", error));
            tile.note_is_error = true;
        }
    }
    add(KitKind::Header, kHeaderBase + header++, {x, 552, w, 28}, kit_text(language, "groupData"));
    caption({x, 592, 290, 32}, "notSaving", true);
    add(KitKind::Button, kBrowse, {x + w - 124, 592, 124, 32}, kit_text(language, "browse"));
    add(KitKind::Button, kPrices, {x, 636, 180, 32}, kit_text(language, "updatePrices")).enabled = false;
    auto& close = add(KitKind::Button, kClose, {kKitWidth - 16 - 104, kKitHeight - 44, 104, 32},
                      kit_text(language, "close"));
    close.scrolls = false;
    page.relayout();
    return page;
}

// Draws the page in the window's surface colour with a divider right of the navigation list.
void paint_kit(ID2D1RenderTarget& rt, const ui::kit::Page& page, const ui::kit::Fonts& fonts,
               ui::PixelText& pixel_text, bool chinese) {
    ui::Canvas c(&rt);
    c.fill(D2D1::RectF(0, 0, kKitWidth, kKitHeight), ui::Role::Surface);
    c.fill(D2D1::RectF(167, 0, 168, kKitHeight), ui::Role::Border);
    c.fill(D2D1::RectF(168, kKitHeight - 56, kKitWidth, kKitHeight - 55), ui::Role::Border);
    page.paint(rt, fonts, &pixel_text, chinese);
}

const char* access_role_name(long role) {
    switch (role) {
        case ROLE_SYSTEM_CHECKBUTTON:
            return "check button";
        case ROLE_SYSTEM_COMBOBOX:
            return "combo box";
        case ROLE_SYSTEM_BUTTONMENU:
            return "menu button";
        case ROLE_SYSTEM_SLIDER:
            return "slider";
        case ROLE_SYSTEM_PAGETAB:
            return "tab";
        case ROLE_SYSTEM_RADIOBUTTON:
            return "radio button";
        case ROLE_SYSTEM_PUSHBUTTON:
            return "button";
        case ROLE_SYSTEM_STATICTEXT:
            return "text";
        case ROLE_SYSTEM_OUTLINEBUTTON:
            return "expander";
        default:
            return "other";
    }
}

bool write_kit_access(const std::filesystem::path& file, const ui::kit::Page& page) {
    std::ofstream out(file, std::ios::binary);
    if (!out) return false;
    for (const auto& item : page.access()) {
        std::string states;
        const std::pair<long, const char*> flags[] = {
            {STATE_SYSTEM_CHECKED, " checked"},     {STATE_SYSTEM_SELECTED, " selected"},
            {STATE_SYSTEM_COLLAPSED, " collapsed"}, {STATE_SYSTEM_HASPOPUP, " has-popup"},
            {STATE_SYSTEM_UNAVAILABLE, " unavailable"}, {STATE_SYSTEM_OFFSCREEN, " offscreen"}};
        for (const auto& [flag, word] : flags)
            if (item.state & flag) states += word;
        if (item.focused) states += " focused";
        out << access_role_name(item.role) << " | " << ui::narrow(item.name) << " | " << ui::narrow(item.value)
            << " |" << states << "\n";
    }
    return static_cast<bool>(out);
}

int kit_pass(Renderer& renderer, const std::filesystem::path& out_dir, int& written) {
    int failures = 0;
    for (const char* language : {"en", "zh"}) {
        auto formats = ui::create_text_formats(renderer.dwrite.p, ui::theme::family(std::string_view(language) == "zh"));
        const ui::kit::Fonts fonts{formats.body, formats.strong, formats.detail};
        for (const auto skin : burndot::kBuiltinSkins) {
            ui::theme::use_skin(skin);
            const std::string skin_part = skin == burndot::SkinChoice::Bite ? "" : std::string("-") + burndot::skin_id(skin);
            for (const bool scrolled : {false, true}) {
                auto page = kit_page(language);
                if (!scrolled) {
                    page.set_focus(kLanguage);
                    const auto theme = page.on_page(*page.find(kTheme));
                    page.pointer_move(static_cast<float>(theme.x + 20), static_cast<float>(theme.y + 10));
                } else {
                    page.set_focus(kTileBase);
                    page.key(burndot::KitKey::Right);
                    page.scroll.scroll_by(page.scroll.maximum());
                    const auto bar = page.scroll_bar();
                    page.pointer_move(static_cast<float>(bar.x + 2), static_cast<float>(bar.y + bar.h - 4));
                }
                if (!scrolled && skin == burndot::SkinChoice::Bite &&
                    !write_kit_access(out_dir / (std::string("kit-access-") + language + ".txt"), page)) {
                    ++failures;
                    std::fprintf(stderr, "failed: kit-access-%s.txt\n", language);
                }
                for (const UINT dpi : {96u, 144u, 192u}) {
                    for (const bool light : {false, true}) {
                        ui::theme::use_light(light);
                        const std::string stem = std::string("kit-") + (scrolled ? "scrolled-" : "top-") + language +
                                                 "-" + std::to_string(dpi * 100 / 96) + skin_part +
                                                 (light ? "-light" : "-dark");
                        const bool ok = renderer.shoot(out_dir / (stem + ".png"), kKitWidth, kKitHeight, dpi,
                                                       [&](ID2D1RenderTarget& target) {
                                                           paint_kit(target, page, fonts, renderer.pixel_text,
                                                                     std::string_view(language) == "zh");
                                                       });
                        ok ? ++written : ++failures;
                        if (!ok) std::fprintf(stderr, "failed: %s\n", stem.c_str());
                    }
                }
            }
        }
        ui::release_text_formats(formats);
    }
    ui::theme::use_skin(burndot::SkinChoice::Bite);
    return failures;
}

// ---- The Settings window's pages (ui/settings_pages.cpp) ----
//
// Each page as the window builds it, with the keyboard focus on its entry in the page list, as
// settings-<page>-<language>-<percent>[-pixel]-<dark|light>.png at 100% and 150%. The time zone box on the
// General page is a native control that is not drawn here; a plain box with its text marks its place. The
// Sources page uses synthetic scan counts and warnings, with the first source opened; it is also drawn
// scrolled to the end of the list as settings-sources-scrolled-<language>-<percent>[-pixel]-<dark|light>.png.

int settings_pass(Renderer& renderer, const std::filesystem::path& out_dir, int& written) {
    int failures = 0;
    burndot::ScanStats scan;
    // A count for every source: the first six as they always were; the later ones take turns with some logs,
    // no logs and no folder, so that the scrolled shot shows each state at the end of the list too.
    const auto files_of = [](int i) {
        constexpr int first[] = {42, 7, 0, 0, 0, 3};
        if (i < static_cast<int>(std::size(first))) return first[i];
        return i % 3 == 0 ? 2 * i : 0;
    };
    for (int i = 0; i < burndot::kSourceCount; ++i) {
        const int files = files_of(i);
        scan.sources[i].files = files;
        scan.sources[i].status = files                 ? burndot::SourceStatus::Ok
                                 : i == 2              ? burndot::SourceStatus::NoLogs
                                 : i == 3              ? burndot::SourceStatus::NoHome
                                 : i > 5 && i % 3 == 1 ? burndot::SourceStatus::NoLogs
                                                       : burndot::SourceStatus::FolderMissing;
        scan.sources[i].rows = files * 31;
        scan.sources[i].tokens = files * 1234567LL;
        scan.sources[i].latest_ms = files ? 1796292300000LL - i * 3600000LL : 0;  // 2026-12-03, UTC
    }
    scan.home = "/home/alice";
    scan.unpriced_models = {"claude-next-preview", "example-model"};  // two vendor groups on Pricing
    scan.searched.push_back({burndot::Source::Claude, "/home/alice/.claude/projects", true, 40});
    scan.searched.push_back({burndot::Source::Claude, "/home/alice/.config/claude/projects", true, 2});
    scan.searched.push_back({burndot::Source::Pi, "/home/alice/.pi/agent/sessions", false, 0});
    // Codex: one log read only in part.
    std::vector<burndot::Warning> warnings;
    burndot::Warning partial("/home/alice/.codex/sessions/rollout.jsonl", "truncated line",
                             burndot::WarningKind::Partial);
    partial.source = burndot::Source::Codex;
    partial.source_set = true;
    warnings.push_back(partial);
    const char* pages[] = {"general", "ball", "sources", "pricing", "about"};
    constexpr int kSourcesPage = 2;
    for (const char* language : {"en", "zh"}) {
        const bool chinese = std::string_view(language) == "zh";
        auto formats = ui::create_text_formats(renderer.dwrite.p, ui::theme::family(chinese));
        const ui::kit::Fonts fonts{formats.body, formats.strong, formats.detail};
        burndot::Settings settings;
        settings.language = language;
        settings.timezone = "UTC";  // the same latest-usage times on every machine
        for (const auto skin : burndot::kBuiltinSkins) {
            ui::theme::use_skin(skin);
            settings.skin = burndot::skin_id(skin);  // the Ball page marks the skin in use
            const std::string skin_part =
                skin == burndot::SkinChoice::Bite ? "" : std::string("-") + burndot::skin_id(skin);
            for (int index = 0; index < 5; ++index) {
                ui::SettingsWindow window;
                // A data folder that does not exist: the pages show it and read no skin from it.
                const std::filesystem::path dir = out_dir / "no-such-data-folder";
                // Sources: Claude opened.
                const auto built = window.preview(index, settings, scan, warnings, dir, 1u, fonts);
                // Sources also scrolled to the end, so that the rows of the newest sources have a picture.
                for (const bool scrolled : {false, true}) {
                    if (scrolled && index != kSourcesPage) continue;
                    auto page = built;
                    page.set_focus(1 + index);
                    if (scrolled) page.scroll.scroll_by(page.scroll.maximum());
                    for (const UINT dpi : kBaseDpis) {
                        for (const bool light : {false, true}) {
                            ui::theme::use_light(light);
                            const std::string stem =
                                std::string("settings-") + pages[index] + (scrolled ? "-scrolled-" : "-") + language +
                                "-" + std::to_string(dpi * 100 / 96) + skin_part + (light ? "-light" : "-dark");
                            const bool ok = renderer.shoot(
                                out_dir / (stem + ".png"), 640, 480, dpi, [&](ID2D1RenderTarget& target) {
                                    ui::Canvas c(&target);
                                    c.fill(D2D1::RectF(0, 0, 640, 480), ui::Role::Surface);
                                    c.fill(D2D1::RectF(180, 0, 181, 480), ui::Role::Border);
                                    c.fill(D2D1::RectF(181, 424, 640, 425), ui::Role::Border);
                                    if (index == 0) {
                                        // Where the native time zone box is.
                                        const auto box = D2D1::RectF(384, 100, 616, 132);
                                        c.fill(box, ui::Role::SurfaceRaised);
                                        c.round(box, 0, ui::Role::Border, true);
                                        c.aligned(kit_text(language, "systemZoneLong"), formats.body,
                                                  D2D1::RectF(394, 100, 610, 132), ui::Role::Ink,
                                                  DWRITE_TEXT_ALIGNMENT_LEADING);
                                    }
                                    page.paint(target, fonts, &renderer.pixel_text, chinese);
                                });
                            ok ? ++written : ++failures;
                            if (!ok) std::fprintf(stderr, "failed: %s\n", stem.c_str());
                        }
                    }
                }
            }
        }
        ui::release_text_formats(formats);
    }
    ui::theme::use_skin(burndot::SkinChoice::Bite);
    return failures;
}

// ---- The Details window (ui/details_window.cpp) ----
//
// The analysis of 90 days of synthetic usage (Claude with logged costs, Codex and Grok priced from the
// table, one Codex model without a price), as details-<view>-<language>-<percent>[-pixel]-<dark|light>.png at
// 100% and 150%, with weekly limits for Codex (running out before its reset) and Claude. Views: 7, 30 and 90
// days of cost, and 30 days of tokens with the mouse on a day; each also scrolled to the Models table (-models)
// and to the end (-scrolled).

constexpr std::int64_t kDetailsNow = 1796292300000LL;  // 2026-12-03 10:45 UTC

burndot::Analysis details_analysis() {
    constexpr std::int64_t kDayMs = 86'400'000;
    const std::int64_t now = kDetailsNow;
    std::vector<burndot::UsageRecord> records;
    for (int ago = 0; ago < 180; ++ago) {
        const std::int64_t stamp = now - ago * kDayMs - 3'600'000;
        // Quieter weekends and a slow rise towards today, so the bars have a shape to review.
        const int weekday = (ago + 3) % 7;
        const double level =
            (weekday >= 5 ? 0.3 : 1.0) * (1.0 + (180 - ago) / 120.0) * (1.0 + 0.35 * ((ago * 37) % 11) / 10.0);
        auto add = [&](burndot::Source source, const char* model, const char* project, double millions) {
            burndot::UsageRecord r;
            r.source = source;
            r.model = model;
            r.project = project;
            r.session_id = std::string(project) + "-" + std::to_string(ago / 2);
            r.timestamp_ms = stamp;
            const auto tokens = static_cast<std::int64_t>(millions * level * 1e6);
            r.input_tokens = tokens / 10;
            r.output_tokens = tokens / 40;
            r.cache_read_tokens = tokens - r.input_tokens - r.output_tokens;
            if (source == burndot::Source::Claude) r.stored_cost_usd = millions * level * 0.9;
            if (source == burndot::Source::Dsh) r.route_provider = "deepseek";
            records.push_back(std::move(r));
        };
        add(burndot::Source::Claude, "claude-sonnet-4-5", "-home-alice-acme", 3.0);
        if (ago % 3 != 1) add(burndot::Source::Codex, "gpt-5", "/home/alice/acme-web", 2.0);
        if (ago < 40 && ago % 2 == 0) add(burndot::Source::Grok, "grok-4.5-build", "/home/alice/tools", 1.2);
        if (ago == 2) add(burndot::Source::Codex, "example-unpriced-model", "/home/alice/acme-web", 0.4);
        // Three more sources, so that the legend takes a second row; DeepSeek Harness is the longest name.
        if (ago % 4 == 0) add(burndot::Source::Pi, "claude-sonnet-4-5", "--home-alice-acme--", 0.5);
        if (ago % 5 == 0) add(burndot::Source::Dsh, "deepseek-v4-pro", "notes", 0.6);
        if (ago < 20) add(burndot::Source::Antigravity, "gemini-3.1-pro-preview", "/home/alice/acme-mobile", 0.3);
    }
    burndot::PriceTable prices;
    prices.load_embedded();
    burndot::ReportOptions options;
    options.timezone = "UTC";  // the same days on every machine
    return burndot::build_analysis(records, prices, options, now, "/home/alice");
}

int details_pass(Renderer& renderer, const std::filesystem::path& out_dir, int& written) {
    int failures = 0;
    const auto analysis = details_analysis();
    // Codex's weekly limit two days into its week at 40 %: at that pace it runs out before the reset.
    // Claude's three days into its week at 20 %: about 47 % by the reset.
    burndot::ScanStats scan;
    scan.weekly_limits[burndot::source_index(burndot::Source::Codex)] =
        burndot::LimitSnapshot{kDetailsNow - 3'600'000, 40, 7 * 24 * 60, kDetailsNow + 5 * 86'400'000LL};
    scan.weekly_limits[burndot::source_index(burndot::Source::Claude)] =
        burndot::LimitSnapshot{kDetailsNow - 3'600'000, 20, 7 * 24 * 60, kDetailsNow + 4 * 86'400'000LL};
    using Scroll = ui::DetailsWindow::PreviewScroll;
    struct View {
        const char* name;
        int window;
        bool tokens;
        int hover_day;
    };
    const View views[] = {
        {"7d", 0, false, -1}, {"30d", 1, false, -1}, {"90d", 2, false, -1}, {"30d-tokens", 1, true, 27}};
    for (const char* language : {"en", "zh"}) {
        const bool chinese = std::string_view(language) == "zh";
        auto formats = ui::create_text_formats(renderer.dwrite.p, ui::theme::family(chinese));
        const ui::DetailsWindow::Fonts fonts{{formats.body, formats.strong, formats.detail}, formats.hero};
        burndot::Settings settings;
        settings.language = language;
        for (const auto skin : burndot::kBuiltinSkins) {
            ui::theme::use_skin(skin);
            const std::string skin_part =
                skin == burndot::SkinChoice::Bite ? "" : std::string("-") + burndot::skin_id(skin);
            for (const View& view : views) {
                for (const auto scroll : {Scroll::Top, Scroll::Models, Scroll::End}) {
                    ui::DetailsWindow window;
                    window.preview(settings, analysis, scan, kDetailsNow, view.window, view.tokens, view.hover_day,
                                   scroll);
                    for (const UINT dpi : kBaseDpis) {
                        for (const bool light : {false, true}) {
                            ui::theme::use_light(light);
                            const std::string stem = std::string("details-") + view.name + "-" + language + "-" +
                                                     std::to_string(dpi * 100 / 96) + skin_part +
                                                     (light ? "-light" : "-dark") +
                                                     (scroll == Scroll::End      ? "-scrolled"
                                                      : scroll == Scroll::Models ? "-models"
                                                                                 : "");
                            const bool ok = renderer.shoot(
                                out_dir / (stem + ".png"), ui::DetailsWindow::kWidth, ui::DetailsWindow::kHeight, dpi,
                                [&](ID2D1RenderTarget& target) {
                                    ui::Canvas c(&target);
                                    c.fill(D2D1::RectF(0, 0, ui::DetailsWindow::kWidth, ui::DetailsWindow::kHeight),
                                           ui::Role::Surface);
                                    window.paint(target, fonts, &renderer.pixel_text);
                                });
                            ok ? ++written : ++failures;
                            if (!ok) std::fprintf(stderr, "failed: %s\n", stem.c_str());
                        }
                    }
                }
            }
        }
        ui::release_text_formats(formats);
    }
    ui::theme::use_skin(burndot::SkinChoice::Bite);
    return failures;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    const std::filesystem::path out_dir = argc > 1 ? std::filesystem::path(argv[1]) : L"card-shots";
    std::error_code error;
    std::filesystem::create_directories(out_dir, error);
    if (error) {
        std::fprintf(stderr, "cannot create the output folder\n");
        return 1;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    int failures = 0, written = 0;
    {
        Renderer renderer;
        if (!renderer.init()) {
            std::fprintf(stderr, "cannot create the Direct2D, DirectWrite or WIC factory\n");
            CoUninitialize();
            return 1;
        }
        // BITE is drawn in both languages and both scales, and the kExtraScaleScenes also at 125%, 175% and
        // 200% (in Chinese, only the review scenes' cards). Other skins are drawn with the skin id in the file
        // name (many-rows-en-100-pixel-dark-card.png), every card and ball in both languages at all five scales,
        // because their text is pixel text, which is set per scale and language.
        struct Pass {
            burndot::SkinChoice skin;
            const char* language;
            bool review_only;  // Only the review scenes' cards.
        };
        static_assert(burndot::kBuiltinSkins.size() == 2, "add a pass for each built-in skin");
        for (const Pass& pass :
             {Pass{burndot::SkinChoice::Bite, "en", false}, Pass{burndot::SkinChoice::Bite, "zh", false},
              Pass{burndot::SkinChoice::Pixel, "en", false}, Pass{burndot::SkinChoice::Pixel, "zh", true}}) {
            const auto skin = pass.skin;
            const char* language = pass.language;
            const bool bite = skin == burndot::SkinChoice::Bite;
            ui::theme::use_skin(skin);
            const std::string skin_part = bite ? "" : std::string("-") + burndot::skin_id(skin);
            auto fonts = ui::create_text_formats(renderer.dwrite.p, ui::theme::family(std::string(language) == "zh"));
            for (const auto& scene : scenes()) {
                const bool review = review_scene(scene.name);
                const ExtraScaleScene* extra = extra_scale_scene(scene.name);
                const bool chinese = std::string_view(language) == "zh";
                const bool extra_card = extra && extra->card && (!chinese || extra->zh);
                const bool extra_ball = extra && extra->ball && !chinese;
                // Other skins draw every card and ball in both languages at all five scales: their text is
                // pixel text, set per scale and language, and audited (write_audit).
                const bool every = !bite;
                if (pass.review_only && (!review || scene.ball_only) && !extra_card && !every) continue;
                burndot::Settings settings;
                settings.language = language;
                settings.cost_mode = scene.cost_mode;
                const auto days = recent_days(scene.chart);
                auto model = burndot::build_panel_model(scene.input);
                model.ball_tucked = scene.tucked;
                model.ball_tucked_edge = scene.edge;
                const auto layout = card_layout(model, scene);
                ui::PanelWindow panel;
                panel.layout(layout);
                panel.input.focus = scene.focus;
                panel.input.hover = scene.hover;
                const std::wstring value = ui::ball_value_text(model);
                const std::wstring caption = ui::widen(ui::ui_string(language, model.ball_caption_key));
                const std::wstring age = L"12" + ui::widen(ui::ui_string(language, "secondsAgo"));
                std::vector<UINT> dpis(std::begin(kBaseDpis), std::end(kBaseDpis));
                if (extra_card || extra_ball || every)
                    dpis.insert(dpis.end(), std::begin(kExtraDpis), std::end(kExtraDpis));
                for (const UINT dpi : dpis) {
                    const bool base_dpi = dpi == kBaseDpis[0] || dpi == kBaseDpis[1];
                    const bool card = every      ? !scene.ball_only
                                      : base_dpi ? !scene.ball_only && (!pass.review_only || review)
                                                 : extra_card;
                    const bool ball = every ? true : base_dpi ? !pass.review_only : extra_ball;
                    for (const bool light : {false, true}) {
                        ui::theme::use_light(light);
                        const std::string stem = std::string(scene.name) + "-" + language + "-" +
                                                 std::to_string(dpi * 100 / 96) + skin_part +
                                                 (light ? "-light" : "-dark");
                        ui::BrushCache colors;
                        bool card_ok = true;
                        std::vector<ui::PixelText::Drawn> drawn;
                        renderer.pixel_text.audit = bite ? nullptr : &drawn;
                        if (card)
                            card_ok = renderer.shoot(
                                out_dir / (stem + "-card.png"), layout.width + 2 * ui::theme::shadow,
                                layout.height + 2 * ui::theme::shadow, dpi, [&](ID2D1RenderTarget& target) {
                                    ui::CardScene card{model, layout, days,          settings,    scene.period,
                                                       age,   0,      scene.loading, scene.failed};
                                    ui::paint_card(target, renderer.dwrite.p, panel, colors, card,
                                                   {{fonts.body, fonts.detail, fonts.tag},
                                                    fonts.title,
                                                    fonts.hero,
                                                    fonts.strong,
                                                    fonts.icon},
                                                   &renderer.pixel_text);
                                });
                        renderer.pixel_text.audit = nullptr;
                        if (card && card_ok && !bite) write_audit(out_dir, stem, drawn);
                        const bool ball_ok =
                            !ball ||
                            renderer.shoot(out_dir / (stem + "-ball.png"), ui::theme::ball_dip, ui::theme::ball_dip,
                                           dpi, [&](ID2D1RenderTarget& target) {
                                               ui::BallWindow::paint(target, model, fonts.ball, fonts.ball_caption,
                                                                     value, caption, renderer.pixel_text, chinese);
                                           });
                        if (card) card_ok ? ++written : ++failures;
                        if (ball) ball_ok ? ++written : ++failures;
                        if (!card_ok || !ball_ok) std::fprintf(stderr, "failed: %s\n", stem.c_str());
                    }
                }
            }
            ui::release_text_formats(fonts);
        }
        failures += example_skin_pass(renderer, out_dir, written);
        failures += kit_pass(renderer, out_dir, written);
        failures += settings_pass(renderer, out_dir, written);
        failures += details_pass(renderer, out_dir, written);
        failures += pixel_text_missing_face_pass(renderer);
    }
    failures += pixel_text_release_pass();
    CoUninitialize();
    std::printf("%d PNG files written, %d failed\n", written, failures);
    return failures == 0 ? 0 : 1;
}
