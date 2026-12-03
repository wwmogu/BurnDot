// Renders the card and the ball off-screen to PNG files, from fixed synthetic inputs.
//
// The pictures are review material: the before and after screenshots for a pull request that changes
// ui/. They go through the same painters as burndot.exe (ui::paint_card and ui::BallWindow::paint),
// into a WIC bitmap instead of a layered window. Nothing is compared against a baseline here.
//
// Usage: burndot_card_shots [output folder]   (default: card-shots in the current folder)
// Each scene is drawn in English and Chinese at 100% and 150% scale, in the dark and the light
// palette whatever the Windows app mode is, as <scene>-<language>-<percent>-<dark|light>-card.png and
// <scene>-<language>-<percent>-<dark|light>-ball.png.
// Card and ball scenes: many-rows (the cost face), no-usage, empty (no logs), loading (first scan) and
// failed. Ball-only scenes, which have no card picture: tokens (the tokens face), long-cost, attention,
// refreshing, and docked-left, docked-right, docked-top, docked-right-failed, docked-right-loading and
// docked-right-empty. A docked ball is parked half outside that screen edge; its picture is the whole
// 64 DIP window, of which only the half away from the edge is on screen.
// Windows high contrast mode changes the colours, exactly as it does in the app.

#include "ball_window.hpp"
#include "brush_cache.hpp"
#include "panel_paint.hpp"
#include "text_formats.hpp"
#include "theme.hpp"
#include "ui_strings.hpp"
#include "utf.hpp"
#include "burndot/panel_layout.hpp"
#include "burndot/panel_model.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/settings.hpp"
#include "burndot/source.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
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
    bool ball_only = false;  // Draw only the ball.
    bool tucked = false;     // The ball is half hidden at `edge`.
    burndot::ScreenEdge edge = burndot::ScreenEdge::Right;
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

    Scene tokens{"tokens", many.input};
    tokens.input.face = burndot::BallFace::TodayTokens;
    tokens.ball_only = true;
    out.push_back(tokens);

    // A long value is drawn smaller rather than cut.
    Scene long_cost{"long-cost", many.input};
    long_cost.input.today = bucket({agent(Source::Claude, {{"claude-sonnet-4-5", 908'000'000}}, 1.1)});
    long_cost.ball_only = true;
    out.push_back(long_cost);

    // A model with no price used today.
    Scene attention{"attention", many.input};
    auto unpriced = agent(Source::Codex, {{"example-new-model", 400'000}}, 0);
    unpriced.model_breakdowns[0].missing_pricing = true;
    attention.input.today = bucket({agent(Source::Claude, {{"claude-sonnet-4-5", 2'600'000}}, 1.1), unpriced});
    attention.ball_only = true;
    out.push_back(attention);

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

// Matches prepare_card in app_card.cpp: both notice slots are measured, only real notices are controls.
burndot::PanelLayout card_layout(burndot::PanelModel& model) {
    const auto count = model.notices.size();
    if (count < 2) model.notices.resize(2);
    constexpr int avail_dip = 900;
    auto layout = burndot::layout_panel(model, -1, avail_dip);
    if (count < 2) {
        model.notices.resize(count);
        const int first = static_cast<int>(burndot::PanelHit::NoticeBase);
        std::erase_if(layout.focus,
                      [&](const auto& box) { return box.id >= first + static_cast<int>(count) && box.id < first + 2; });
    }
    return layout;
}

struct Renderer {
    Com<ID2D1Factory> d2d;
    Com<IDWriteFactory> dwrite;
    Com<IWICImagingFactory> wic;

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
        for (const char* language : {"en", "zh"}) {
            auto fonts = ui::create_text_formats(renderer.dwrite.p, ui::theme::family(std::string(language) == "zh"));
            burndot::Settings settings;
            settings.language = language;
            for (const auto& scene : scenes()) {
                const auto days = recent_days(scene.chart);
                auto model = burndot::build_panel_model(scene.input);
                model.ball_tucked = scene.tucked;
                model.ball_tucked_edge = scene.edge;
                const auto layout = card_layout(model);
                ui::PanelWindow panel;
                panel.layout(layout);
                const std::wstring value = ui::ball_value_text(model);
                const std::wstring caption = ui::widen(ui::ui_string(language, model.ball_caption_key));
                const std::wstring age = L"12" + ui::widen(ui::ui_string(language, "secondsAgo"));
                for (const UINT dpi : {96u, 144u}) {
                    for (const bool light : {false, true}) {
                        ui::theme::use_light(light);
                        const std::string stem = std::string(scene.name) + "-" + language + "-" +
                                                 std::to_string(dpi * 100 / 96) + (light ? "-light" : "-dark");
                        ui::BrushCache colors;
                        bool card_ok = true;
                        if (!scene.ball_only)
                            card_ok = renderer.shoot(
                                out_dir / (stem + "-card.png"), layout.width + 2 * ui::theme::shadow,
                                layout.height + 2 * ui::theme::shadow, dpi, [&](ID2D1RenderTarget& target) {
                                    ui::CardScene card{
                                        model, layout, days,          settings,    burndot::PanelPeriod::ThisWeek,
                                        age,   0,      scene.loading, scene.failed};
                                    ui::paint_card(target, renderer.dwrite.p, panel, colors, card,
                                                   {{fonts.body, fonts.detail, fonts.tag}, fonts.title, fonts.hero});
                                });
                        const bool ball_ok = renderer.shoot(
                            out_dir / (stem + "-ball.png"), ui::theme::ball_dip, ui::theme::ball_dip, dpi,
                            [&](ID2D1RenderTarget& target) {
                                ui::BallWindow::paint(target, model, fonts.ball, fonts.ball_caption, value, caption);
                            });
                        if (!scene.ball_only) card_ok ? ++written : ++failures;
                        ball_ok ? ++written : ++failures;
                        if (!card_ok || !ball_ok) std::fprintf(stderr, "failed: %s\n", stem.c_str());
                    }
                }
            }
            ui::release_text_formats(fonts);
        }
    }
    CoUninitialize();
    std::printf("%d PNG files written, %d failed\n", written, failures);
    return failures == 0 ? 0 : 1;
}
