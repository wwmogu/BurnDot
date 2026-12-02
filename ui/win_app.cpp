#include "ball_window.hpp"
#include "panel_window.hpp"
#include "details_window.hpp"
#include "action_strip.hpp"
#include "native_properties.hpp"
#include "settings_window.hpp"
#include "report_window.hpp"
#include "access.hpp"
#include "dpi.hpp"
#include "brush_cache.hpp"
#include "surface.hpp"
#include "panel_paint.hpp"
#include "view_text.hpp"
#include "utf.hpp"
#include "burndot/geometry.hpp"
#include "burndot/burndot.hpp"
#include "burndot/panel_layout.hpp"
#include "burndot/refresh_state.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <d2d1.h>
#include <dwrite.h>

namespace {

constexpr UINT kMsgLoaded = WM_APP + 1;
constexpr UINT kMsgTray = WM_APP + 2;
constexpr int kBallDip = ui::theme::ball_dip;
constexpr int kPanelW = 400;
constexpr int kPanelH = 660;
constexpr int kShadow = ui::theme::shadow;
constexpr UINT_PTR kAnimTimer = 1;
constexpr UINT_PTR kHideTimer = 2;
constexpr UINT_PTR kProgressTimer = 3;
constexpr UINT_PTR kClockTimer = 4;
constexpr UINT_PTR kRefreshTimer = 5;
constexpr UINT_PTR kDwellTimer = 6;
constexpr int kAnimMs = 180;

struct Snapshot {
    int generation = 0;
    bool done = false;
    bool recent = false;
    bool failed = false;
    burndot::Summary summary;
    burndot::ScanStats stats;
    std::vector<burndot::Warning> warnings;
};

struct ControlDip {
    HWND hwnd = nullptr;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct ScrollDialog {
    HWND hwnd = nullptr;
    UINT dpi = 96;
    int content_dip = 0;
    int client_dip_w = 0;
    int client_dip_h = 0;
    int scroll = 0;
    DWORD style = 0;
    DWORD exstyle = 0;
    HFONT font = nullptr;
    std::vector<ControlDip> controls;
};

struct App {
    HINSTANCE instance = nullptr;
    HWND ball = nullptr;
    HWND panel = nullptr;
    HWND detail = nullptr;
    UINT dpi = 96;
    ui::BallWindow ball_ui;
    bool hidden = false;
    bool panel_open = false;
    bool menu_open = false;
    burndot::RefreshState refresh;
    // Copy of refresh.generation that the worker thread reads.
    std::atomic<int> live_generation{0};
    burndot::PanelPeriod view = burndot::PanelPeriod::Today;
    int custom_from = 0;
    int custom_until = 0;
    int expanded = 0;

    std::atomic<Snapshot*> pending{nullptr};
    std::atomic<int> prog_done[burndot::kSourceCount];
    std::atomic<int> prog_total[burndot::kSourceCount];
    std::atomic<bool> scan_stop{false};
    std::thread worker;
    std::chrono::steady_clock::time_point updated_at{};
    burndot::Settings settings_data;
    std::filesystem::path data_dir;
    burndot::Summary summary;
    burndot::ScanStats stats;
    std::vector<burndot::Warning> warnings;
    burndot::BallSpot spot{};
    bool animating = false;
    bool anim_hide = false;
    int anim_elapsed = 0;
    int anim_x0 = 0;
    int anim_y0 = 0;
    int anim_x1 = 0;
    int anim_y1 = 0;
    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dwrite = nullptr;
    ui::Surface ball_surface, panel_surface;
    ID2D1DCRenderTarget*& panel_target = panel_surface.target;
    IDWriteTextFormat* ball_font = nullptr;
    IDWriteTextFormat* ball_caption_font = nullptr;
    IDWriteTextFormat* title_font = nullptr;
    IDWriteTextFormat* hero_font = nullptr;
    IDWriteTextFormat* body_font = nullptr;
    IDWriteTextFormat* small_font = nullptr;
    IDWriteTextFormat* tag_font = nullptr;
    HWND ball_tip = nullptr;
    burndot::PanelModel panel_model;
    burndot::PanelLayout card_layout;
    HDC screen = nullptr;

    HICON icon = nullptr;
    bool tray_added = false;
    NOTIFYICONDATAW tray{};

    ui::PanelWindow card;
    ui::BrushCache panel_colors;
    bool have_stats = false;
    ui::SettingsWindow settings_ui;
    ScrollDialog choice_ui;
    bool dialog_done = false;
    int dialog_result = 0;
    HWND detail_edit = nullptr;
    ui::ReportWindow report;
    HWND& report_window = report.hwnd;
    HBRUSH edit_brush = nullptr;
};

App g;
const ui::DialogStyle& dialog_style() {
    static ui::DialogStyle style{};
    style = {g.d2d, [] { return g.small_font; }};
    return style;
}

int scale_at(int dip, UINT dpi) { return ui::pixels(dip, dpi); }
int scale(int dip) { return scale_at(dip, g.ball ? ui::window_dpi(g.ball) : g.dpi); }

using ui::narrow;
using ui::widen;

const wchar_t* font_family() { return ui::theme::family(g.settings_data.language == "zh"); }
std::wstring trw(const char* id) { return widen(ui::ui_string(g.settings_data.language, id)); }

using ui::grouped;
using ui::money_full;
using ui::money_short;

using ui::adjust_frame;
using ui::dpi_for_monitor;
using ui::work_of;

HMONITOR monitor_for_ball() {
    if (g.ball) return MonitorFromWindow(g.ball, MONITOR_DEFAULTTONEAREST);
    POINT cursor{};
    GetCursorPos(&cursor);
    return MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
}

HWND z_order() { return g.settings_data.always_on_top ? HWND_TOPMOST : HWND_NOTOPMOST; }

void release_format(IDWriteTextFormat*& format) {
    if (format) format->Release();
    format = nullptr;
}

void rebuild_fonts() {
    release_format(g.ball_font);
    release_format(g.ball_caption_font);
    release_format(g.title_font);
    release_format(g.hero_font);
    release_format(g.body_font);
    release_format(g.small_font);
    release_format(g.tag_font);
    if (!g.dwrite) return;
    // Sizes are DIPs. The render target's per-monitor DPI turns them into pixels.
    auto make = [&](float size, DWRITE_FONT_WEIGHT weight, IDWriteTextFormat** out) {
        g.dwrite->CreateTextFormat(font_family(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                   size, L"", out);
        if (*out) (*out)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };
    make(15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &g.ball_font);
    make(9.0f, DWRITE_FONT_WEIGHT_NORMAL, &g.ball_caption_font);
    make(18.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &g.title_font);
    make(28.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &g.hero_font);
    make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, &g.body_font);
    make(11.0f, DWRITE_FONT_WEIGHT_NORMAL, &g.small_font);
    make(10.0f, DWRITE_FONT_WEIGHT_NORMAL, &g.tag_font);
    if (g.ball_font) {
        g.ball_font->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        g.ball_font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (g.ball_caption_font) {
        g.ball_caption_font->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        g.ball_caption_font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void message_box(HWND owner, const std::wstring& text, UINT flags = MB_OK) {
    MessageBoxW(owner, text.c_str(), trw("title").c_str(), flags);
}

int ball_size_px() { return std::max(scale(kBallDip), 1); }

void move_ball(int x, int y, bool paint_after);

void paint_ball();
void paint_panel();
void place_panel_window();
void show_panel(bool open);
void start_refresh();
void remember_position();
void fill_detail();

void animate_to(int x, int y, bool hiding) {
    if (!ui::theme::client_animation()) {
        g.animating = false;
        g.hidden = hiding;
        move_ball(x, y, true);
        if (!hiding) remember_position();
        return;
    }
    RECT window{};
    GetWindowRect(g.ball, &window);
    g.animating = true;
    g.anim_hide = hiding;
    g.anim_elapsed = 0;
    g.anim_x0 = window.left;
    g.anim_y0 = window.top;
    g.anim_x1 = x;
    g.anim_y1 = y;
    SetTimer(g.ball, kAnimTimer, 16, nullptr);
}

void arm_hide_timer() {
    if (!g.ball) return;
    if (!burndot::auto_hide_allowed(g.spot.docked, g.ball_ui.hovering, g.ball_ui.dragging, g.panel_open) ||
        g.settings_ui.hwnd || g.choice_ui.hwnd || g.animating) {
        KillTimer(g.ball, kHideTimer);
        return;
    }
    SetTimer(g.ball, kHideTimer, 2000, nullptr);
}

void show_ball_fully() {
    KillTimer(g.ball, kHideTimer);
    if (!g.hidden && !g.anim_hide) {
        paint_ball();
        return;
    }
    g.hidden = false;
    paint_ball();
    animate_to(g.spot.x, g.spot.y, false);
}

void step_animation() {
    g.anim_elapsed += 16;
    const int x = burndot::ease_position(g.anim_x0, g.anim_x1, g.anim_elapsed, kAnimMs);
    const int y = burndot::ease_position(g.anim_y0, g.anim_y1, g.anim_elapsed, kAnimMs);
    move_ball(x, y, true);
    if (g.anim_elapsed >= kAnimMs) {
        KillTimer(g.ball, kAnimTimer);
        g.animating = false;
        g.hidden = g.anim_hide;
        move_ball(g.anim_x1, g.anim_y1, true);
        if (!g.hidden) {
            remember_position();
            arm_hide_timer();
        }
    }
}

void release_ball() {
    if (!g.ball) return;
    KillTimer(g.ball, kDwellTimer);
    KillTimer(g.ball, kHideTimer);
    POINT cursor{};
    GetCursorPos(&cursor);
    const auto work = work_of(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST));
    RECT window{};
    GetWindowRect(g.ball, &window);
    const auto plan = burndot::plan_rest(work, window.left, window.top, ball_size_px(), 0);
    g.hidden = false;
    g.spot = plan.spot;
    move_ball(plan.spot.x, plan.spot.y, true);
    if (plan.action == burndot::RestAction::Wait)
        SetTimer(g.ball, kDwellTimer, burndot::kSnapDwellMs, nullptr);
    else
        remember_position();
}

void begin_half_hide() {
    if (!g.ball || g.hidden ||
        !burndot::auto_hide_allowed(g.spot.docked, g.ball_ui.hovering, g.ball_ui.dragging, g.panel_open))
        return;
    const auto work = work_of(MonitorFromWindow(g.ball, MONITOR_DEFAULTTONEAREST));
    const auto hidden = burndot::half_hide_ball(work, g.spot, ball_size_px());
    animate_to(hidden.x, hidden.y, true);
}

void move_ball(int x, int y, bool paint_after) {
    if (!g.ball) return;
    const int size = ball_size_px();
    SetWindowPos(g.ball, z_order(), x, y, size, size, SWP_NOACTIVATE);
    if (paint_after) paint_ball();
    if (g.panel_open) place_panel_window();
}

void remember_position() {
    g.settings_data.ball_x = g.spot.x;
    g.settings_data.ball_y = g.spot.y;
    if (g.data_dir.empty()) return;
    std::string error;
    burndot::save_settings(g.data_dir, g.settings_data, error);
}

void reset_position() {
    const auto work = work_of(monitor_for_ball());
    g.spot = burndot::default_ball(work, ball_size_px());
    g.hidden = false;
    KillTimer(g.ball, kHideTimer);
    KillTimer(g.ball, kDwellTimer);
    animate_to(g.spot.x, g.spot.y, false);
}

struct MonitorPick {
    std::vector<burndot::WorkArea> areas;
    std::vector<HMONITOR> monitors;
};
BOOL CALLBACK collect_monitor(HMONITOR monitor, HDC, LPRECT, LPARAM param) {
    auto* pick = reinterpret_cast<MonitorPick*>(param);
    pick->areas.push_back(work_of(monitor));
    pick->monitors.push_back(monitor);
    return TRUE;
}
HMONITOR monitor_for_saved_point() {
    MonitorPick pick;
    EnumDisplayMonitors(nullptr, nullptr, collect_monitor, reinterpret_cast<LPARAM>(&pick));
    if (g.settings_data.ball_x && g.settings_data.ball_y) {
        const int index = burndot::pick_monitor(*g.settings_data.ball_x, *g.settings_data.ball_y, pick.areas);
        if (index >= 0) return pick.monitors[static_cast<std::size_t>(index)];
        g.settings_data.ball_x.reset();
        g.settings_data.ball_y.reset();
    }
    return MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
}
void place_ball_from_settings() {
    const HMONITOR monitor = monitor_for_saved_point();
    g.dpi = dpi_for_monitor(monitor);
    const auto work = work_of(monitor);
    const int size = ball_size_px();
    if (g.settings_data.ball_x && g.settings_data.ball_y) {
        g.spot = burndot::restore_ball(work, *g.settings_data.ball_x, *g.settings_data.ball_y, size);
    } else {
        g.spot = burndot::default_ball(work, size);
    }
}
void follow_monitors() {
    if (!g.ball) return;
    place_ball_from_settings();
    burndot::BallSpot placed = g.spot;
    if (g.hidden && g.spot.docked)
        placed = burndot::half_hide_ball(work_of(monitor_for_ball()), g.spot, ball_size_px());
    rebuild_fonts();
    move_ball(placed.x, placed.y, true);
}

int progress_done() {
    int sum = 0;
    for (int i = 0; i < burndot::kSourceCount; ++i) sum += g.prog_done[i].load();
    return sum;
}
int progress_total() {
    int sum = 0;
    for (int i = 0; i < burndot::kSourceCount; ++i) sum += g.prog_total[i].load();
    return sum;
}

std::wstring age_text() {
    if (!g.refresh.have_update) return L"—";
    const auto seconds =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - g.updated_at).count();
    if (seconds < 5) return trw("justNow");
    if (seconds < 60) return std::to_wstring(seconds) + trw("secondsAgo");
    return std::to_wstring(seconds / 60) + trw("minutesAgo");
}

using ui::ymd_text;

burndot::PanelModelInput make_model_input() {
    int week_start = 0;
    burndot::parse_week_start(g.settings_data.start_of_week, week_start);
    const auto span = burndot::period_span(g.view, g.summary.anchor, week_start, g.custom_from, g.custom_until);
    burndot::PanelModelInput input;
    input.viewed = burndot::summarize_span(g.summary.daily, span);
    input.today = g.summary.today;
    input.week = g.summary.week;
    input.scan = g.stats;
    input.warnings = g.warnings;
    input.face = burndot::ball_face_from_name(g.settings_data.ball_face);
    input.source_mask = g.settings_data.ball_sources;
    input.loading = g.refresh.loading;
    input.have_update = g.refresh.have_update;
    input.scan_failed = g.refresh.scan_failed && !g.refresh.loading;
    input.error_text = g.refresh.loading ? std::string() : g.summary.error;
    input.have_data_dir = !g.data_dir.empty();
    input.progress_done = progress_done();
    input.progress_total = progress_total();
    input.range_begin = ymd_text(span.from_yyyymmdd);
    input.range_end = ymd_text(span.until_yyyymmdd);
    return input;
}

int card_avail_dip() {
    const auto work = work_of(g.ball ? MonitorFromWindow(g.ball, MONITOR_DEFAULTTONEAREST) : monitor_for_ball());
    const int height = std::max(0, work.bottom - work.top);
    return std::max(200, static_cast<int>(ui::dips(height, g.dpi)) - 2 * kShadow - 8);
}

void prepare_card() {
    g.panel_model = burndot::build_panel_model(make_model_input());
    const int expanded = g.expanded == 0 ? -1 : g.expanded - 1;
    // Measure both notice slots, but expose only real notices as controls.
    const auto count = g.panel_model.notices.size();
    if (count < 2) g.panel_model.notices.resize(2);
    g.card_layout = burndot::layout_panel(g.panel_model, expanded, card_avail_dip());
    if (count < 2) {
        g.panel_model.notices.resize(count);
        const int base = static_cast<int>(burndot::PanelHit::NoticeBase);
        std::erase_if(g.card_layout.focus,
                      [&](const auto& box) { return box.id >= base + static_cast<int>(count) && box.id < base + 2; });
    }
    g.card.layout(g.card_layout);
}

std::wstring ball_value_text(const burndot::PanelModel& model) {
    if (model.ball == burndot::BallVisual::Failed) return L"!";
    if (model.ball == burndot::BallVisual::NoLogs) return L"—";
    if (model.ball == burndot::BallVisual::Scanning) {
        if (model.progress_total <= 0) return L"…";
        return std::to_wstring(model.progress_done * 100 / std::max(model.progress_total, 1)) + L"%";
    }
    if (model.ball_show_tokens) return widen(burndot::compact_count(model.ball_tokens));
    std::string money = money_short(model.ball_cost);
    if (model.ball_approximate) money.insert(money.begin(), '~');
    return widen(money);
}

std::wstring ball_sentence(const burndot::PanelModel& model) {
    std::wstring text = trw(model.show_caption ? model.ball_caption_key : "capToday");
    if (!text.empty() && text.front() >= L'a' && text.front() <= L'z') text.front() -= L'a' - L'A';
    text += L" · ";
    text += ball_value_text(model);
    if (model.ball_approximate && model.ball != burndot::BallVisual::Scanning &&
        model.ball != burndot::BallVisual::Failed && model.ball != burndot::BallVisual::NoLogs) {
        text += L" ";
        text += trw("est");
    }
    if (!model.ball_show_tokens && model.ball != burndot::BallVisual::Scanning &&
        model.ball != burndot::BallVisual::Failed && model.ball != burndot::BallVisual::NoLogs) {
        text += L" · ";
        text += widen(burndot::compact_count(model.ball_tokens));
        text += L" ";
        text += trw("capTokens");
    }
    text += L" · ";
    text += trw("updated");
    text += L" ";
    text += age_text();
    return text;
}

void publish_ball_text(const std::wstring& text) {
    if (g.ball) SetWindowTextW(g.ball, text.c_str());

    if (g.tray_added) {
        g.tray.szTip[text.copy(g.tray.szTip, 127)] = L'\0';
        g.tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &g.tray);
    }
    if (!g.ball_tip || !g.ball) return;
    TOOLINFOW info{};
    info.cbSize = sizeof(info);
    info.hwnd = g.ball;
    info.uId = reinterpret_cast<UINT_PTR>(g.ball);
    info.lpszText = const_cast<wchar_t*>(text.c_str());
    SendMessageW(g.ball_tip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&info));
}

void paint_ball() {
    if (!g.ball || g.refresh.closing) return;
    const int size = ball_size_px();
    if (!g.ball_font || !g.ball_surface.ensure(g.d2d, g.screen, size, size, ui::window_dpi(g.ball))) return;
    auto* rt = g.ball_surface.target;
    RECT box{0, 0, size, size};
    if (FAILED(rt->BindDC(g.ball_surface.dc, &box))) {
        g.ball_surface.reset();
        return;
    }
    rt->BeginDraw();
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    prepare_card();
    const burndot::PanelModel& model = g.panel_model;
    ui::BallWindow::paint(*rt, model, g.ball_font, g.ball_caption_font, ball_value_text(model),
                          trw(model.ball_caption_key));
    HRESULT end = rt->EndDraw();
    publish_ball_text(ball_sentence(model));
    ui::access_publish(g.ball, ball_sentence(model), ROLE_SYSTEM_PUSHBUTTON, {});

    if (FAILED(end)) {
        g.ball_surface.reset();
        return;
    }
    const bool interactive = g.ball_ui.hovering || g.ball_ui.dragging || g.panel_open || g.ball_ui.down || !g.hidden;
    const int alpha = burndot::opacity_for_state(g.settings_data.opacity_percent, interactive);
    ui::BallWindow::present(g.ball, g.screen, g.ball_surface.dc, size, alpha);
}

void paint_panel() {
    if (!g.panel || !g.panel_open || g.refresh.closing || !g.d2d) return;
    prepare_card();
    // The panel is one HWND. Include its keyboard target in the accessible
    // window name until individual painted children have fragment providers.
    const int focus = g.card.input.focus;
    std::wstring title = ball_sentence(g.panel_model);
    const char* key = nullptr;
    switch (static_cast<burndot::PanelHit>(focus)) {
        using enum burndot::PanelHit;
        case Refresh:
            key = "refresh";
            break;
        case Settings:
            key = "settings";
            break;
        case Close:
            key = "close";
            break;
        case RangeToday:
            key = "today";
            break;
        case RangeWeek:
            key = "week";
            break;
        case RangeMonth:
            key = "month";
            break;
        case RangeMore:
            key = "moreRanges";
            break;
        case ModeAuto:
            key = "segAuto";
            break;
        case ModeTable:
            key = "segTable";
            break;
        case ModeLogged:
            key = "segLogged";
            break;
        case Details:
            key = "details";
            break;
        case ShowFolders:
            key = "showFolders";
            break;
        default:
            break;
    }
    const int row = focus - static_cast<int>(burndot::PanelHit::RowBase);
    if (row >= 0 && static_cast<size_t>(row) < g.panel_model.rows.size()) key = g.panel_model.rows[row].label_key;
    if (key) title = trw(key) + L" · " + title;
    SetWindowTextW(g.panel, title.c_str());
    RECT window{};
    GetWindowRect(g.panel, &window);
    const int width = std::max<int>(window.right - window.left, 1);
    const int height = std::max<int>(window.bottom - window.top, 1);
    const UINT panel_dpi = ui::window_dpi(g.panel);
    if (width != g.panel_surface.width || height != g.panel_surface.height) g.panel_colors.clear();
    if (!g.panel_surface.ensure(g.d2d, g.screen, width, height, panel_dpi)) return;
    RECT box{0, 0, width, height};
    if (FAILED(g.panel_target->BindDC(g.panel_surface.dc, &box))) {
        g.panel_colors.clear();
        g.panel_surface.reset();
        return;
    }

    g.panel_target->BeginDraw();
    g.panel_target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    g.panel_target->Clear(D2D1::ColorF(0, 0, 0, 0));
    ui::CardScene scene{g.panel_model,          g.card_layout,       g.summary.recent_days,
                        g.settings_data,        g.view,              age_text(),
                        g.card.scroll_offset(), g.refresh.loading,   g.refresh.failed || g.refresh.scan_failed};
    ui::paint_card(*g.panel_target, g.dwrite, g.card, g.panel_colors, scene,
                   {{g.body_font, g.small_font, g.tag_font}, g.title_font, g.hero_font});

    HRESULT end = g.panel_target->EndDraw();

    if (FAILED(end)) {
        g.panel_colors.clear();
        g.panel_surface.reset();
        return;
    }
    POINT origin{window.left, window.top};
    SIZE size{width, height};
    POINT source{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(g.panel, g.screen, &origin, &size, g.panel_surface.dc, &source, 0, &blend, ULW_ALPHA);
    g.card.publish_access(g.panel, ball_sentence(g.panel_model), [](int id) {
        const char* key = nullptr;
        switch (static_cast<burndot::PanelHit>(id)) {
            using enum burndot::PanelHit;
            case Refresh:
                key = "refresh";
                break;
            case Settings:
                key = "settings";
                break;
            case Close:
                key = "close";
                break;
            case RangeToday:
                key = "today";
                break;
            case RangeWeek:
                key = "week";
                break;
            case RangeMonth:
                key = "month";
                break;
            case RangeMore:
                key = "moreRanges";
                break;
            case ModeAuto:
                key = "segAuto";
                break;
            case ModeTable:
                key = "segTable";
                break;
            case ModeLogged:
                key = "segLogged";
                break;
            case Details:
                key = "details";
                break;
            case ShowFolders:
                key = "showFolders";
                break;
            default:
                break;
        }
        const int row = id - static_cast<int>(burndot::PanelHit::RowBase);
        if (row >= 0 && static_cast<std::size_t>(row) < g.panel_model.rows.size()) {
            const auto& model_row = g.panel_model.rows[static_cast<std::size_t>(row)];
            std::wstring name = trw(model_row.label_key);
            if (model_row.show_numbers) {
                name += L" ";
                name += widen(grouped(model_row.tokens));
                name += L" ";
                name += widen(money_short(model_row.cost));
            }
            return name;
        }
        const int notice = id - static_cast<int>(burndot::PanelHit::NoticeBase);
        if (notice >= 0 && static_cast<std::size_t>(notice) < g.panel_model.notices.size()) return trw("partialLogs");
        return key ? trw(key) : std::wstring();
    });
}

void place_panel_window() {
    if (!g.panel || !g.ball) return;
    prepare_card();
    RECT ball{};
    GetWindowRect(g.ball, &ball);
    const auto work = work_of(MonitorFromWindow(g.ball, MONITOR_DEFAULTTONEAREST));
    const int gap = scale(10);
    const int width = scale(g.card_layout.width + 2 * kShadow);
    const int height = scale(g.card_layout.height + 2 * kShadow);
    const auto placed = burndot::place_panel(work, ball.left, ball.top, ball.right - ball.left, width, height, gap);
    SetWindowPos(g.panel, z_order(), placed.outer.x, placed.outer.y, placed.outer.w, placed.outer.h, SWP_NOACTIVATE);
    if (g.panel_open) paint_panel();
}
void show_panel(bool open) {
    g.panel_open = open;
    if (!g.panel) return;
    if (open) {
        show_ball_fully();
        place_panel_window();
        ShowWindow(g.panel, SW_SHOW);
        SetForegroundWindow(g.panel);
        paint_ball();
        paint_panel();
        SetTimer(g.ball, kClockTimer, 1000, nullptr);
        KillTimer(g.ball, kHideTimer);
    } else {
        ShowWindow(g.panel, SW_HIDE);
        KillTimer(g.ball, kClockTimer);
        paint_ball();
        arm_hide_timer();
    }
}

void apply_snapshot() {
    Snapshot* snapshot = g.pending.exchange(nullptr, std::memory_order_acq_rel);
    if (!snapshot) return;
    burndot::SnapshotArrival arrival;
    arrival.generation = snapshot->generation;
    arrival.done = snapshot->done;
    arrival.recent = snapshot->recent;
    arrival.scan_failed = snapshot->stats.failed;
    arrival.summary_error = !snapshot->summary.error.empty();
    arrival.shown_summary_error = !g.summary.error.empty();
    const auto step = burndot::snapshot_arrived(g.refresh, arrival);
    g.refresh = step.state;
    if (!step.effects.accept_snapshot) {
        delete snapshot;
        return;
    }
    if (step.effects.replace_numbers) {
        g.summary = std::move(snapshot->summary);
        g.stats = std::move(snapshot->stats);
        g.have_stats = !arrival.scan_failed;
    }
    g.warnings = std::move(snapshot->warnings);
    if (step.effects.mark_updated) g.updated_at = std::chrono::steady_clock::now();
    delete snapshot;
    if (step.effects.repaint) {
        paint_ball();
        if (g.panel_open) paint_panel();
        if (g.detail_edit && IsWindowVisible(g.detail)) fill_detail();
    }
    if (step.effects.start_queued) start_refresh();
}

burndot::LoadOptions make_load_options() {
    burndot::LoadOptions options;
    wchar_t profile[32768];
    DWORD length = GetEnvironmentVariableW(L"USERPROFILE", profile, 32768);
    if (length == 0 || length >= 32768) length = GetEnvironmentVariableW(L"HOME", profile, 32768);
    if (length > 0 && length < 32768) options.discover.home = profile;
    auto env = [](const wchar_t* name) {
        wchar_t buffer[32768];
        const DWORD n = GetEnvironmentVariableW(name, buffer, 32768);
        if (n == 0 || n >= 32768) return std::string();
        return narrow(std::wstring(buffer, n));
    };
    options.discover.claude_config_dir_env = env(L"CLAUDE_CONFIG_DIR");
    options.discover.codex_home_env = env(L"CODEX_HOME");
    options.discover.grok_home_env = env(L"GROK_HOME");
    options.discover.pi_session_dir_env = env(L"PI_CODING_AGENT_SESSION_DIR");
    options.discover.pi_agent_dir_env = env(L"PI_CODING_AGENT_DIR");
    options.discover.pi_agent_alias_env = env(L"PI_AGENT_DIR");
    options.discover.dsh_home_env = env(L"DSH_HOME");
    options.data_dir = g.data_dir;
    options.use_cache = !g.data_dir.empty();
    options.language = g.settings_data.language;
    const auto now =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    options.recent_cutoff_ms = now - 40LL * 24 * 60 * 60 * 1000;
    return options;
}

burndot::ReportOptions make_report_options() {
    burndot::ReportOptions options;
    burndot::cost_mode_from_name(g.settings_data.cost_mode, options.mode);
    options.timezone = g.settings_data.timezone.empty() ? "local" : g.settings_data.timezone;
    options.start_of_week = g.settings_data.start_of_week.empty() ? "monday" : g.settings_data.start_of_week;
    options.by_agent = true;
    options.language = g.settings_data.language;
    options.exclude_cn_holidays = g.settings_data.exclude_cn_holidays;
    return options;
}

void start_refresh() {
    const auto step = burndot::refresh_requested(g.refresh, g.ball != nullptr);
    if (!step.effects.start_worker) {
        g.refresh = step.state;
        return;
    }
    if (g.worker.joinable()) g.worker.join();
    g.refresh = step.state;
    g.live_generation.store(g.refresh.generation);
    for (int i = 0; i < burndot::kSourceCount; ++i) {
        g.prog_done[i].store(0);
        g.prog_total[i].store(0);
    }
    if (step.effects.repaint) {
        paint_ball();
        if (g.panel_open) paint_panel();
        if (g.detail && IsWindowVisible(g.detail)) fill_detail();
    }
    const int generation = g.refresh.generation;
    HWND window = g.ball;
    auto load = make_load_options();
    auto report = make_report_options();
    const auto now =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    load.on_progress = [](const burndot::FileProgress& progress) {
        for (int i = 0; i < burndot::kSourceCount; ++i) {
            g.prog_done[i].store(progress.done_by_source[i]);
            g.prog_total[i].store(progress.total_by_source[i]);
        }
    };
    // Progress is live, but totals, diagnostics and warnings are one publication
    // from the finished load. A source-prefix scan is not a usable UI snapshot.
    try {
        g.worker = std::thread([load, report, now, generation, window]() mutable {
            burndot::LoadOutput loaded;
            try {
                loaded = burndot::load_usage(load);
            } catch (const std::exception& ex) {
                burndot::note_scan_exception(loaded.scan, loaded.warnings, ex.what());
            } catch (...) {
                burndot::note_scan_exception(loaded.scan, loaded.warnings,
                                                burndot::tr(report.language, "scanFailed"));
            }
            if (g.scan_stop.load() || generation != g.live_generation.load()) return;
            auto* snapshot = new Snapshot;
            snapshot->generation = generation;
            snapshot->done = true;
            snapshot->recent = true;
            snapshot->stats = loaded.scan;
            snapshot->warnings = loaded.warnings;
            snapshot->summary = burndot::summarize_current(loaded.records, loaded.prices, report, now);
            snapshot->failed = loaded.scan.failed || !snapshot->summary.error.empty();
            Snapshot* previous = g.pending.exchange(snapshot, std::memory_order_acq_rel);
            delete previous;
            PostMessageW(window, kMsgLoaded, 0, 0);
        });
    } catch (...) {
        const auto failed = burndot::worker_start_failed(g.refresh);
        g.refresh = failed.state;
        g.summary.error = burndot::tr(g.settings_data.language, "scanFailed");
        if (failed.effects.repaint) paint_ball();
    }
}

void layout_dialog(ScrollDialog& dialog) {
    if (!dialog.hwnd) return;
    RECT client{};
    GetClientRect(dialog.hwnd, &client);
    const int view = std::max<int>(client.bottom - client.top, 1);
    const int content = scale_at(dialog.content_dip, dialog.dpi);
    const int max_scroll = std::max(0, content - view);
    if (dialog.scroll > max_scroll) dialog.scroll = max_scroll;
    if (dialog.scroll < 0) dialog.scroll = 0;
    SCROLLINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    info.nMin = 0;
    info.nMax = std::max(content, view);
    info.nPage = static_cast<UINT>(view);
    info.nPos = dialog.scroll;
    SetScrollInfo(dialog.hwnd, SB_VERT, &info, TRUE);
    ShowScrollBar(dialog.hwnd, SB_VERT, max_scroll > 0 ? TRUE : FALSE);
    for (const auto& control : dialog.controls) {
        if (!control.hwnd) continue;
        SetWindowPos(control.hwnd, nullptr, scale_at(control.x, dialog.dpi),
                     scale_at(control.y, dialog.dpi) - dialog.scroll, scale_at(control.w, dialog.dpi),
                     scale_at(control.h, dialog.dpi), SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void place_dialog(ScrollDialog& dialog, int client_dip_w, int client_dip_h) {
    if (!dialog.hwnd) return;
    dialog.dpi = dpi_for_monitor(monitor_for_ball());
    dialog.client_dip_w = client_dip_w;
    dialog.client_dip_h = client_dip_h;
    const int client_w = scale_at(client_dip_w, dialog.dpi);
    const int client_h = scale_at(client_dip_h, dialog.dpi);
    RECT framed{0, 0, client_w, client_h};
    adjust_frame(framed, dialog.style, dialog.exstyle, dialog.dpi);
    const int outer_w = framed.right - framed.left;
    const int outer_h = framed.bottom - framed.top;
    const auto placed = burndot::center_in_work(work_of(monitor_for_ball()), outer_w, outer_h);
    SetWindowPos(dialog.hwnd, HWND_TOPMOST, placed.outer.x, placed.outer.y, placed.outer.w, placed.outer.h, 0);
    layout_dialog(dialog);
}

void scroll_dialog(ScrollDialog& dialog, int delta) {
    dialog.scroll += delta;
    layout_dialog(dialog);
}

bool dialog_scroll_message(ScrollDialog& dialog, UINT message, WPARAM wparam, LPARAM) {
    if (!dialog.hwnd) return false;
    if (message == WM_VSCROLL) {
        RECT client{};
        GetClientRect(dialog.hwnd, &client);
        const int page = std::max<int>(client.bottom, 1);
        switch (LOWORD(wparam)) {
            case SB_LINEUP:
                scroll_dialog(dialog, -scale_at(24, dialog.dpi));
                break;
            case SB_LINEDOWN:
                scroll_dialog(dialog, scale_at(24, dialog.dpi));
                break;
            case SB_PAGEUP:
                scroll_dialog(dialog, -page);
                break;
            case SB_PAGEDOWN:
                scroll_dialog(dialog, page);
                break;
            case SB_THUMBTRACK:
                dialog.scroll = HIWORD(wparam);
                layout_dialog(dialog);
                break;
            default:
                break;
        }
        return true;
    }
    if (message == WM_MOUSEWHEEL) {
        scroll_dialog(dialog, -GET_WHEEL_DELTA_WPARAM(wparam) / 2);
        return true;
    }
    return false;
}

HWND add_control(ScrollDialog& dialog, const wchar_t* klass, const std::wstring& text, DWORD style, int x, int y, int w,
                 int h, int id) {
    HWND control = CreateWindowExW(0, klass, text.c_str(), WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, dialog.hwnd,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g.instance, nullptr);
    if (dialog.font) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(dialog.font), TRUE);
    dialog.controls.push_back({control, x, y, w, h});
    return control;
}

void destroy_dialog_font(ScrollDialog& dialog) {
    if (dialog.font) DeleteObject(dialog.font);
    dialog.font = nullptr;
    dialog.controls.clear();
    dialog.hwnd = nullptr;
}

void copy_wide(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory) {
        void* locked = GlobalLock(memory);
        if (locked) {
            std::memcpy(locked, text.c_str(), bytes);
            GlobalUnlock(memory);
            SetClipboardData(CF_UNICODETEXT, memory);
        } else {
            GlobalFree(memory);
        }
    }
    CloseClipboard();
}

std::wstring detail_text() {
    std::string text;
    if (g.refresh.loading) {
        text += burndot::tr(g.settings_data.language, "scanStillRunning");
        text += "\r\n\r\n";
    }
    text += burndot::format_diagnose(g.stats, g.warnings, g.settings_data.language);
    if (text.empty()) {
        text = std::string(burndot::tr(g.settings_data.language, "scanStillRunning")) + "\r\n";
    }
    return widen(text);
}

void layout_editor(HWND hwnd, HWND edit) {
    if (!hwnd || !edit) return;
    RECT client{};
    GetClientRect(hwnd, &client);
    const UINT dpi = ui::window_dpi(hwnd);
    const int button_h = std::max(scale_at(36, dpi), 28);
    const int edit_h = std::max(0, static_cast<int>(client.bottom) - button_h - scale_at(12, dpi));
    SetWindowPos(edit, nullptr, 0, 0, std::max<int>(client.right, 1), std::max(edit_h, 1), SWP_NOZORDER);
    MoveWindow(GetDlgItem(hwnd, ui::ActionStrip::control_id), scale_at(12, dpi), edit_h,
               std::max<int>(1, client.right - scale_at(24, dpi)), button_h, TRUE);
}

void fill_detail() {
    if (!g.detail_edit) return;
    ui::DetailsWindow::update(g.detail_edit,
                              ui::detail_sections(g.stats, g.warnings, g.settings_data.language, g.have_stats),
                              detail_text(), g.settings_data.language,
                              g.refresh.loading       ? trw("scanStillRunning")
                              : g.refresh.scan_failed ? trw(g.have_stats ? "scanFailedKeep" : "scanFailed")
                                                      : L"");
}

void open_report();

void open_details() {
    if (g.detail && IsWindow(g.detail)) {
        if (!IsWindowVisible(g.detail)) ui::DetailsWindow::collapse(g.detail_edit);
        fill_detail();
        ShowWindow(g.detail, SW_SHOW);
        SetForegroundWindow(g.detail);
        return;
    }
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    const DWORD exstyle = WS_EX_TOPMOST | WS_EX_DLGMODALFRAME;
    g.detail = CreateWindowExW(exstyle, L"BurnDotDetail", trw("details").c_str(), style, 0, 0, 100, 100, g.ball,
                               nullptr, g.instance, nullptr);
    ui::dark_caption(g.detail);
    ScrollDialog placed;
    placed.hwnd = g.detail;
    placed.style = style;
    placed.exstyle = exstyle;
    place_dialog(placed, 520, 420);
    g.detail_edit = ui::DetailsWindow::create(g.detail, g.instance, dialog_style());
    ui::ActionStrip::create(g.detail, dialog_style(), 2, {trw("copy"), trw("reportProblem"), trw("close")});
    fill_detail();
    layout_editor(g.detail, g.detail_edit);
    ShowWindow(g.detail, SW_SHOW);
}

void open_report() {
    const std::string body = burndot::build_problem_report(g.stats, g.warnings, g.settings_data.language, "Windows");
    const std::wstring text =
        widen(std::string(burndot::tr(g.settings_data.language, "reportHint")) + "\r\n\r\n" + body);
    g.report.translate = trw;
    g.report.show(g.ball, g.instance, text, dialog_style(), [](HWND hwnd, DWORD style, DWORD exstyle) {
        ScrollDialog placed;
        placed.hwnd = hwnd;
        placed.style = style;
        placed.exstyle = exstyle;
        place_dialog(placed, 520, 460);
    });
}

void open_issue_from_edit(HWND edit, HWND owner) {
    const int length = GetWindowTextLengthW(edit);
    std::wstring wide(static_cast<std::size_t>(std::max(length, 0)) + 1, L'\0');
    GetWindowTextW(edit, wide.data(), length + 1);
    wide.resize(static_cast<std::size_t>(std::max(length, 0)));
    const std::string body = narrow(wide);
    const burndot::IssueLink link = burndot::github_issue_link(
        burndot::kReportIssueUrl, ui::ui_string(g.settings_data.language, "issueTitle"), body);
    if (!link.prefilled) {
        copy_wide(owner, wide);
        message_box(owner, trw("reportTooLong"), MB_ICONINFORMATION);
    }
    ShellExecuteW(owner, L"open", widen(link.url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void set_button_caption(HWND parent, int id, const char* key) {
    if (!parent) return;
    if (HWND strip = GetDlgItem(parent, ui::ActionStrip::control_id)) {
        ui::ActionStrip::caption(strip, id, trw(key));
    }
}

void relabel_documents() {
    if (g.detail) {
        SetWindowTextW(g.detail, trw("details").c_str());
        set_button_caption(g.detail, 2, "copy");
        set_button_caption(g.detail, 3, "reportProblem");
        set_button_caption(g.detail, 4, "close");
        fill_detail();
    }
    if (g.report_window) {
        SetWindowTextW(g.report_window, trw("reportProblem").c_str());
        set_button_caption(g.report_window, 2, "copy");
        set_button_caption(g.report_window, 3, "openIssue");
        set_button_caption(g.report_window, 4, "close");
    }
}

std::optional<std::filesystem::path> pick_folder(HWND owner) {
    IFileDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileDialog,
                                reinterpret_cast<void**>(&dialog)))) {
        return std::nullopt;
    }
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    if (FAILED(dialog->Show(owner))) {
        dialog->Release();
        return std::nullopt;
    }
    IShellItem* item = nullptr;
    std::optional<std::filesystem::path> path;
    if (SUCCEEDED(dialog->GetResult(&item)) && item) {
        PWSTR name = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name) {
            path = name;
            CoTaskMemFree(name);
        }
        item->Release();
    }
    dialog->Release();
    return path;
}

bool persist_settings(HWND owner, const burndot::Settings& draft, const std::filesystem::path& directory) {
    const std::string language_before = g.settings_data.language;
    burndot::TimeZone parsed;
    std::string error;
    if (!burndot::TimeZone::parse(draft.timezone, parsed, error)) {
        message_box(owner, widen(error), MB_ICONWARNING);
        return false;
    }
    if (!directory.empty() && directory != g.data_dir) {
        if (!burndot::write_saved_data_dir(directory, error)) {
            message_box(owner, widen(error), MB_ICONWARNING);
            return false;
        }
        g.data_dir = directory;
    }
    g.settings_data = draft;
    rebuild_fonts();
    if (!g.data_dir.empty()) {
        std::string write_error;
        burndot::save_settings(g.data_dir, g.settings_data, write_error);
    }
    if (g.settings_data.language != language_before) relabel_documents();
    SetWindowPos(g.ball, z_order(), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (g.panel) SetWindowPos(g.panel, z_order(), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    paint_ball();
    if (g.panel_open) paint_panel();
    start_refresh();
    return true;
}

void prices_changed(const std::filesystem::path& directory) {
    if (g.data_dir.empty()) g.data_dir = directory;
    start_refresh();
}

LRESULT CALLBACK choice_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (dialog_scroll_message(g.choice_ui, message, wparam, lparam)) return 0;
    if (message == WM_COMMAND && HIWORD(wparam) == BN_CLICKED) {
        g.dialog_result = LOWORD(wparam);
        g.dialog_done = true;
        return 0;
    }
    if (message == WM_CTLCOLOREDIT || message == WM_CTLCOLORSTATIC || message == WM_CTLCOLORLISTBOX)
        return ui::dark_field(wparam);
    if (message == WM_ERASEBKGND) return ui::erase_dialog(hwnd, wparam);
    if (message == WM_DPICHANGED) {
        g.choice_ui.dpi = HIWORD(wparam);
        ui::suggested_rect(hwnd, lparam);
        HFONT next =
            CreateFontW(-scale_at(15, g.choice_ui.dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, font_family());
        for (const auto& control : g.choice_ui.controls) {
            if (control.hwnd) SendMessageW(control.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(next), TRUE);
        }
        if (g.choice_ui.font) DeleteObject(g.choice_ui.font);
        g.choice_ui.font = next;
        layout_dialog(g.choice_ui);
        return 0;
    }
    if (message == WM_SIZE) {
        layout_dialog(g.choice_ui);
        return 0;
    }
    if (message == WM_CLOSE) {
        g.dialog_result = 3;
        g.dialog_done = true;
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT color_edit(WPARAM wparam) {
    SetTextColor(reinterpret_cast<HDC>(wparam), RGB(20, 24, 28));
    SetBkColor(reinterpret_cast<HDC>(wparam), RGB(248, 246, 242));
    if (!g.edit_brush) g.edit_brush = CreateSolidBrush(RGB(248, 246, 242));
    return reinterpret_cast<LRESULT>(g.edit_brush);
}

LRESULT CALLBACK detail_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_ERASEBKGND) return ui::erase_dialog(hwnd, wparam);
    if (message == WM_SIZE) {
        layout_editor(hwnd, g.detail_edit);
        return 0;
    }
    if (message == WM_COMMAND && HIWORD(wparam) == BN_CLICKED) {
        if (LOWORD(wparam) == 2 && g.detail_edit) {
            copy_wide(hwnd, detail_text());
            message_box(hwnd, trw("copied"));
        } else if (LOWORD(wparam) == 3) {
            open_report();
        } else if (LOWORD(wparam) == 4) {
            ShowWindow(hwnd, SW_HIDE);
        }
        return 0;
    }
    if (message == WM_CTLCOLOREDIT) return color_edit(wparam);
    if (message == WM_DPICHANGED) {
        ui::suggested_rect(hwnd, lparam);
        layout_editor(hwnd, g.detail_edit);
        return 0;
    }
    if (message == WM_CLOSE) {
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    if (message == WM_DESTROY) {
        if (g.detail == hwnd) {
            g.detail = nullptr;
            g.detail_edit = nullptr;
        }
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void report_action(HWND hwnd, HWND edit, int id) {
    if (id == 3) {
        open_issue_from_edit(edit, hwnd);
        return;
    }
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(edit)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(edit, text.data(), static_cast<int>(text.size()))));
    copy_wide(hwnd, text);
    message_box(hwnd, trw("copied"));
}

int ask_first_run() {
    g.dialog_done = false;
    g.dialog_result = 3;
    g.choice_ui = {};
    g.choice_ui.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VSCROLL;
    g.choice_ui.exstyle = WS_EX_TOPMOST | WS_EX_DLGMODALFRAME;
    g.choice_ui.content_dip = 280;
    g.choice_ui.hwnd = CreateWindowExW(g.choice_ui.exstyle, L"BurnDotChoice", trw("title").c_str(),
                                       g.choice_ui.style, 0, 0, 100, 100, nullptr, nullptr, g.instance, nullptr);
    ui::dark_caption(g.choice_ui.hwnd);
    place_dialog(g.choice_ui, 460, 280);
    g.choice_ui.font =
        CreateFontW(-scale_at(15, g.choice_ui.dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, font_family());
    add_control(g.choice_ui, L"STATIC", trw("firstRun"), 0, 16, 16, 420, 80, 0);
    const char* ids[] = {"chooseFolder", "portable", "noSave"};
    for (int i = 0; i < 3; ++i) {
        add_control(g.choice_ui, L"BUTTON", trw(ids[i]), WS_TABSTOP, 16, 110 + i * 40, 420, 32, i + 1);
    }
    layout_dialog(g.choice_ui);
    ShowWindow(g.choice_ui.hwnd, SW_SHOW);
    MSG message;
    while (!g.dialog_done) {
        const BOOL got = GetMessageW(&message, nullptr, 0, 0);
        if (got == 0) {
            g.dialog_done = true;
            PostQuitMessage(static_cast<int>(message.wParam));
            break;
        }
        if (got == -1) break;
        if (!IsDialogMessageW(g.choice_ui.hwnd, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    DestroyWindow(g.choice_ui.hwnd);
    destroy_dialog_font(g.choice_ui);
    return g.dialog_result;
}

// First launch follows the Windows display language; a saved choice in settings.json wins.
std::string system_language() {
    wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
    if (!GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH)) return "en";
    return burndot::language_for_locale(narrow(name));
}

void choose_data_dir() {
    const std::string language = system_language();
    g.settings_data.language = language;
    g.data_dir = burndot::read_saved_data_dir();
    if (!g.data_dir.empty()) {
        g.settings_data = burndot::load_settings(g.data_dir, language);
        return;
    }
    for (;;) {
        const int choice = ask_first_run();
        if (choice == 1) {
            auto folder = pick_folder(nullptr);
            if (!folder) continue;
            std::string error;
            if (!burndot::write_saved_data_dir(*folder, error)) message_box(nullptr, widen(error), MB_ICONWARNING);
            g.data_dir = *folder;
            break;
        }
        if (choice == 2) {
            g.data_dir = burndot::portable_data_dir();
            std::string error;
            if (!g.data_dir.empty() && !burndot::write_saved_data_dir(g.data_dir, error)) {
                message_box(nullptr, widen(error), MB_ICONWARNING);
            }
            break;
        }
        g.data_dir.clear();
        break;
    }
    if (!g.data_dir.empty()) g.settings_data = burndot::load_settings(g.data_dir, language);
    if (g.settings_data.opacity_percent < 40 || g.settings_data.opacity_percent > 100)
        g.settings_data.opacity_percent = 100;
}

void edit_settings() {
    g.settings_ui.show(g.ball, g.panel, monitor_for_ball(), dialog_style(), g.settings_data, g.data_dir, g.stats,
                       {persist_settings, pick_folder, prices_changed});
    paint_ball();
    if (g.panel_open)
        paint_panel();
    else
        arm_hide_timer();
}

void show_menu(HWND hwnd, bool tray) {
    if (g.ball_tip) {
        SendMessageW(g.ball_tip, TTM_POP, 0, 0);
        SendMessageW(g.ball_tip, TTM_ACTIVATE, FALSE, 0);
    }
    HMENU menu = CreatePopupMenu();
    if (tray) AppendMenuW(menu, MF_STRING, 5, trw(IsWindowVisible(g.ball) ? "hide" : "show").c_str());
    AppendMenuW(menu, MF_STRING, 1, trw("refresh").c_str());
    AppendMenuW(menu, MF_STRING, 2, trw("settings").c_str());
    AppendMenuW(menu, MF_STRING, 3, trw("resetPosition").c_str());
    AppendMenuW(menu, MF_STRING, 6, trw("reportProblem").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 4, trw("quit").c_str());
    POINT point;
    GetCursorPos(&point);
    SetForegroundWindow(hwnd);
    g.menu_open = true;
    const int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd, nullptr);
    g.menu_open = false;
    DestroyMenu(menu);
    if (g.ball_tip) SendMessageW(g.ball_tip, TTM_ACTIVATE, TRUE, 0);
    if (command == 1)
        start_refresh();
    else if (command == 2)
        edit_settings();
    else if (command == 3)
        reset_position();
    else if (command == 6)
        open_report();
    else if (command == 4)
        DestroyWindow(g.ball);
    else if (command == 5) {
        if (IsWindowVisible(g.ball)) {
            show_panel(false);
            ShowWindow(g.ball, SW_HIDE);
        } else {
            ShowWindow(g.ball, SW_SHOW);
            show_ball_fully();
            paint_ball();
            start_refresh();
        }
    }
}

void add_tray() {
    g.tray = {};
    g.tray.cbSize = sizeof(g.tray);
    g.tray.hWnd = g.ball;
    g.tray.uID = 1;
    g.tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g.tray.uCallbackMessage = kMsgTray;
    g.tray.hIcon = g.icon;
    trw("title").copy(g.tray.szTip, std::size(g.tray.szTip) - 1);
    g.tray_added = Shell_NotifyIconW(NIM_ADD, &g.tray) == TRUE;
}

// The tray icon is the application icon from the resources (id 1, see ui/version.rc.in).
// The drawn amber dot below is the fallback when the resource cannot be loaded.
HICON make_icon() {
    if (auto* loaded = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                      GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                                      LR_DEFAULTCOLOR))) {
        return loaded;
    }
    BITMAPV5HEADER header{};
    header.bV5Size = sizeof(header);
    header.bV5Width = 16;
    header.bV5Height = -16;
    header.bV5Planes = 1;
    header.bV5BitCount = 32;
    header.bV5Compression = BI_BITFIELDS;
    header.bV5RedMask = 0x00FF0000;
    header.bV5GreenMask = 0x0000FF00;
    header.bV5BlueMask = 0x000000FF;
    header.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!color || !bits) return LoadIconW(nullptr, IDI_APPLICATION);
    auto* pixels = static_cast<std::uint32_t*>(bits);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            const int dx = x - 7;
            const int dy = y - 7;
            pixels[y * 16 + x] = (dx * dx + dy * dy <= 36) ? 0xFFE0A106u : 0;
        }
    }
    HBITMAP mask = CreateBitmap(16, 16, 1, 1, nullptr);
    ICONINFO info{};
    info.fIcon = TRUE;
    info.hbmColor = color;
    info.hbmMask = mask;
    HICON icon = CreateIconIndirect(&info);
    DeleteObject(color);
    DeleteObject(mask);
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

LRESULT CALLBACK ball_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_RBUTTONUP:
            show_menu(hwnd, false);
            return 0;
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            if (message == WM_SETTINGCHANGE && wparam != SPI_SETWORKAREA) break;
            follow_monitors();
            return 0;
        case WM_GETOBJECT: {
            LRESULT result = 0;
            if (ui::access_wm_getobject(hwnd, wparam, lparam, result)) return result;
            break;
        }
        case WM_DPICHANGED: {
            g.dpi = HIWORD(wparam);
            rebuild_fonts();
            const auto work = work_of(monitor_for_ball());
            g.spot = burndot::restore_ball(work, g.spot.x, g.spot.y, ball_size_px());
            burndot::BallSpot placed = g.spot;
            if (g.hidden && g.spot.docked) placed = burndot::half_hide_ball(work, g.spot, ball_size_px());
            move_ball(placed.x, placed.y, true);
            return 0;
        }
        case WM_TIMER:
            if (wparam == kAnimTimer)
                step_animation();
            else if (wparam == kHideTimer) {
                KillTimer(hwnd, kHideTimer);
                begin_half_hide();
            } else if (wparam == kDwellTimer) {
                KillTimer(hwnd, kDwellTimer);
                if (!g.ball_ui.dragging && g.ball) {
                    RECT window{};
                    GetWindowRect(g.ball, &window);
                    const auto work = work_of(MonitorFromWindow(g.ball, MONITOR_DEFAULTTONEAREST));
                    const auto plan =
                        burndot::plan_rest(work, window.left, window.top, ball_size_px(), burndot::kSnapDwellMs);
                    g.spot = plan.spot;
                    if (plan.action == burndot::RestAction::Snap)
                        animate_to(plan.spot.x, plan.spot.y, false);
                    else {
                        move_ball(plan.spot.x, plan.spot.y, true);
                        remember_position();
                    }
                }
            } else if (wparam == kProgressTimer) {
                if (g.refresh.loading) {
                    paint_ball();
                    if (g.panel_open) paint_panel();
                }
            } else if (wparam == kClockTimer) {
                if (g.panel_open) paint_panel();
            } else if (wparam == kRefreshTimer && IsWindowVisible(hwnd)) {
                start_refresh();
            }
            return 0;
        case kMsgLoaded:
            apply_snapshot();
            return 0;
        case kMsgTray:
            if (lparam == WM_RBUTTONUP || lparam == WM_CONTEXTMENU)
                show_menu(hwnd, true);
            else if (lparam == WM_LBUTTONUP || lparam == NIN_KEYSELECT) {
                ShowWindow(g.ball, SW_SHOW);
                show_panel(!g.panel_open);
            }
            return 0;
        case WM_DESTROY:
            g.refresh = burndot::closing(g.refresh).state;
            g.scan_stop.store(true);
            if (g.worker.joinable()) g.worker.join();
            if (g.tray_added) {
                Shell_NotifyIconW(NIM_DELETE, &g.tray);
                g.tray_added = false;
            }
            if (g.panel) DestroyWindow(g.panel);
            if (g.detail) DestroyWindow(g.detail);
            if (g.report_window) DestroyWindow(g.report_window);
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

bool ask_custom_dates(int& from, int& until) {
    g.dialog_done = false;
    g.dialog_result = 0;
    g.choice_ui = {};
    g.choice_ui.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VSCROLL;
    g.choice_ui.exstyle = WS_EX_TOPMOST | WS_EX_DLGMODALFRAME;
    g.choice_ui.content_dip = 220;
    g.choice_ui.hwnd = CreateWindowExW(g.choice_ui.exstyle, L"BurnDotChoice", trw("customRange").c_str(),
                                       g.choice_ui.style, 0, 0, 100, 100, g.panel, nullptr, g.instance, nullptr);
    ui::dark_caption(g.choice_ui.hwnd);
    place_dialog(g.choice_ui, 420, 220);
    g.choice_ui.font =
        CreateFontW(-scale_at(15, g.choice_ui.dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, font_family());
    add_control(g.choice_ui, L"STATIC", trw("fromDate"), 0, 16, 16, 80, 22, 0);
    add_control(g.choice_ui, L"STATIC", trw("toDate"), 0, 16, 56, 80, 22, 0);
    HWND from_edit =
        add_control(g.choice_ui, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 100, 14, 280, 24, 10);
    HWND to_edit =
        add_control(g.choice_ui, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 100, 54, 280, 24, 11);
    auto show_date = [](int ymd) {
        if (ymd < 10000101) return std::wstring();
        wchar_t buf[16];
        std::swprintf(buf, 16, L"%04d-%02d-%02d", ymd / 10000, (ymd / 100) % 100, ymd % 100);
        return std::wstring(buf);
    };
    SetWindowTextW(from_edit, show_date(from).c_str());
    SetWindowTextW(to_edit, show_date(until).c_str());
    add_control(g.choice_ui, L"BUTTON", trw("apply"), WS_TABSTOP | BS_DEFPUSHBUTTON, 180, 110, 100, 30, 1);
    add_control(g.choice_ui, L"BUTTON", trw("close"), WS_TABSTOP, 290, 110, 100, 30, 2);
    layout_dialog(g.choice_ui);
    ShowWindow(g.choice_ui.hwnd, SW_SHOW);
    bool ok = false;
    MSG message;
    for (;;) {
        g.dialog_done = false;
        while (!g.dialog_done) {
            const BOOL got = GetMessageW(&message, nullptr, 0, 0);
            if (got == 0) {
                g.dialog_done = true;
                PostQuitMessage(static_cast<int>(message.wParam));
                break;
            }
            if (got == -1) break;
            if (!IsDialogMessageW(g.choice_ui.hwnd, &message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        if (g.dialog_result != 1) break;
        wchar_t left[32];
        wchar_t right[32];
        GetWindowTextW(from_edit, left, 32);
        GetWindowTextW(to_edit, right, 32);
        int parsed_from = 0;
        int parsed_until = 0;
        if (burndot::parse_ymd(narrow(left), parsed_from) && burndot::parse_ymd(narrow(right), parsed_until)) {
            from = parsed_from;
            until = parsed_until;
            ok = true;
            break;
        }
        message_box(g.choice_ui.hwnd, trw("badDate"), MB_ICONWARNING);
    }
    DestroyWindow(g.choice_ui.hwnd);
    destroy_dialog_font(g.choice_ui);
    return ok;
}

void choose_more_range(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, trw("yesterday").c_str());
    AppendMenuW(menu, MF_STRING, 2, trw("last7").c_str());
    AppendMenuW(menu, MF_STRING, 3, trw("last30").c_str());
    AppendMenuW(menu, MF_STRING, 4, trw("thisYear").c_str());
    AppendMenuW(menu, MF_STRING, 5, trw("allRange").c_str());
    AppendMenuW(menu, MF_STRING, 6, trw("customRange").c_str());
    POINT point;
    GetCursorPos(&point);
    SetForegroundWindow(hwnd);
    g.menu_open = true;
    const int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd, nullptr);
    g.menu_open = false;
    DestroyMenu(menu);
    g.card.input.press = g.card.input.hover = 0;
    paint_panel();
    if (command == 1)
        g.view = burndot::PanelPeriod::Yesterday;
    else if (command == 2)
        g.view = burndot::PanelPeriod::Last7;
    else if (command == 3)
        g.view = burndot::PanelPeriod::Last30;
    else if (command == 4)
        g.view = burndot::PanelPeriod::ThisYear;
    else if (command == 5)
        g.view = burndot::PanelPeriod::All;
    else if (command == 6) {
        int from = g.custom_from;
        int until = g.custom_until;
        if (!ask_custom_dates(from, until)) return;
        g.custom_from = from;
        g.custom_until = until;
        g.view = burndot::PanelPeriod::Custom;
    } else {
        return;
    }
    paint_panel();
}

void activate_panel(HWND hwnd, int hit) {
    if (hit == 2)
        start_refresh();
    else if (hit == 3)
        edit_settings();
    else if (hit == 4)
        show_panel(false);
    else if (hit >= 10 && hit < 13) {
        g.view = hit == 11   ? burndot::PanelPeriod::ThisWeek
                 : hit == 12 ? burndot::PanelPeriod::ThisMonth
                             : burndot::PanelPeriod::Today;
        g.card.reset_scroll();
        place_panel_window();
    } else if (hit == 16) {
        choose_more_range(hwnd);
    } else if (hit >= 17 && hit <= 19) {
        const char* mode = hit == 18 ? "calculate" : hit == 19 ? "display" : "auto";
        if (g.settings_data.cost_mode != mode) {
            g.settings_data.cost_mode = mode;
            if (!g.data_dir.empty()) {
                std::string error;
                burndot::save_settings(g.data_dir, g.settings_data, error);
            }
            start_refresh();
        }
    } else if (hit >= 20 && hit < 20 + burndot::kSourceCount) {
        const int row = hit - 19;
        g.expanded = g.expanded == row ? 0 : row;
        place_panel_window();
    } else if (hit == 30 || hit == 31 || hit == 32 || hit == 33) {
        open_details();
    }
}

void register_classes() {
    WNDCLASSEXW ball{};
    ball.cbSize = sizeof(ball);
    ball.lpfnWndProc = ui::BallWindow::proc;
    ball.hInstance = g.instance;
    ball.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    ball.lpszClassName = L"BurnDotBall";
    RegisterClassExW(&ball);
    WNDCLASSEXW panel{};
    panel.cbSize = sizeof(panel);
    panel.lpfnWndProc = ui::PanelWindow::proc;
    panel.hInstance = g.instance;
    panel.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    panel.lpszClassName = L"BurnDotPanel";
    RegisterClassExW(&panel);
    WNDCLASSEXW settings{};
    settings.cbSize = sizeof(settings);
    settings.lpfnWndProc = ui::SettingsWindow::proc;
    settings.hInstance = g.instance;
    settings.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    settings.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    settings.lpszClassName = L"BurnDotSettings";
    RegisterClassExW(&settings);
    WNDCLASSEXW choice{};
    choice.cbSize = sizeof(choice);
    choice.lpfnWndProc = choice_proc;
    choice.hInstance = g.instance;
    choice.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    choice.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    choice.lpszClassName = L"BurnDotChoice";
    RegisterClassExW(&choice);
    WNDCLASSEXW detail{};
    detail.cbSize = sizeof(detail);
    detail.lpfnWndProc = detail_proc;
    detail.hInstance = g.instance;
    detail.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    detail.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    detail.lpszClassName = L"BurnDotDetail";
    RegisterClassExW(&detail);
    WNDCLASSEXW report{};
    report.cbSize = sizeof(report);
    g.report.action = report_action;
    report.lpfnWndProc = ui::ReportWindow::proc;
    report.hInstance = g.instance;
    report.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    report.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    report.lpszClassName = L"BurnDotReport";
    RegisterClassExW(&report);
}

using ui::enable_dpi_awareness;

int run_ui(HINSTANCE instance) {
    g.instance = instance;
    enable_dpi_awareness();
    g.dpi = dpi_for_monitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (HMODULE themes = LoadLibraryW(L"uxtheme.dll")) {
        using SetPreferredAppMode = int(WINAPI*)(int);
        using FlushMenuThemes = void(WINAPI*)();
        auto set_mode = ui::function_cast<SetPreferredAppMode>(GetProcAddress(themes, MAKEINTRESOURCEA(135)));
        auto flush = ui::function_cast<FlushMenuThemes>(GetProcAddress(themes, MAKEINTRESOURCEA(136)));
        if (set_mode) set_mode(2);
        if (flush) flush();
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    register_classes();
    choose_data_dir();
    if (FAILED(
            D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_ID2D1Factory, reinterpret_cast<void**>(&g.d2d)))) {
        message_box(nullptr, trw("graphicsUnavailable"), MB_ICONERROR);
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    const GUID write_factory{0xb859ee5a, 0xd838, 0x4b5b, {0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48}};
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, write_factory, reinterpret_cast<IUnknown**>(&g.dwrite));
    rebuild_fonts();
    g.icon = make_icon();
    g.screen = GetDC(nullptr);
    place_ball_from_settings();
    const int size = ball_size_px();
    g.ball_ui.begin_drag = [](HWND hwnd) {
        KillTimer(hwnd, kHideTimer);
        KillTimer(hwnd, kDwellTimer);
        KillTimer(hwnd, kAnimTimer);
        g.animating = g.anim_hide = false;
        if (g.hidden) {
            g.hidden = false;
            move_ball(g.spot.x, g.spot.y, false);
        }
    };
    g.ball_ui.enter = [] {
        if (g.hidden) show_ball_fully();
    };
    g.ball_ui.leave = arm_hide_timer;
    g.ball_ui.click = [] { show_panel(!g.panel_open); };
    g.ball_ui.move = [](int x, int y) { move_ball(x, y, true); };
    g.ball_ui.drop = release_ball;
    g.ball_ui.repaint = paint_ball;
    g.ball_ui.app_proc = ball_proc;
    g.ball = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"BurnDotBall", trw("title").c_str(),
                             WS_POPUP, g.spot.x, g.spot.y, size, size, nullptr, nullptr, instance, &g.ball_ui);
    ui::accessible_property(g.ball, nullptr, ROLE_SYSTEM_PUSHBUTTON);
    g.card.activate = activate_panel;
    g.card.repaint = paint_panel;
    g.card.keep_open = [] {
        if (g.menu_open || g.settings_ui.hwnd) return true;
        if (g.choice_ui.hwnd && IsWindowVisible(g.choice_ui.hwnd)) return true;
        if (g.detail && IsWindowVisible(g.detail)) return true;
        if (g.report.hwnd && IsWindowVisible(g.report.hwnd)) return true;
        return GetForegroundWindow() == g.ball;
    };
    g.card.copy_text = [] {
        prepare_card();
        std::wstring text = trw("title");
        text += L"\r\n";
        text += widen(money_short(g.panel_model.hero_cost));
        text += L"  ";
        text += widen(grouped(g.panel_model.hero_tokens));
        text += L" ";
        text += trw("capTokens");
        for (const auto& row : g.panel_model.rows) {
            text += L"\r\n";
            text += trw(row.label_key);
            text += L"  ";
            if (row.show_numbers) {
                text += widen(grouped(row.tokens));
                text += L"  ";
                text += widen(money_short(row.cost));
            } else {
                text += trw("noUsage");
            }
        }
        copy_wide(g.panel, text);
    };
    g.panel =
        CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"BurnDotPanel", trw("title").c_str(),
                        WS_POPUP, 0, 0, scale(kPanelW), scale(kPanelH), g.ball, nullptr, instance, &g.card);
    if (!g.settings_data.always_on_top) {
        SetWindowPos(g.ball, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(g.panel, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    add_tray();
    g.ball_tip =
        CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT,
                        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, g.ball, nullptr, instance, nullptr);
    if (g.ball_tip) {
        TOOLINFOW info{};
        info.cbSize = sizeof(info);
        info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        info.hwnd = g.ball;
        info.uId = reinterpret_cast<UINT_PTR>(g.ball);
        static std::wstring tip_title = trw("title");
        info.lpszText = tip_title.data();
        SendMessageW(g.ball_tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
        SendMessageW(g.ball_tip, TTM_SETDELAYTIME, TTDT_INITIAL, 500);
        SendMessageW(g.ball_tip, TTM_SETMAXTIPWIDTH, 0, 420);
        SendMessageW(g.ball_tip, TTM_SETTIPBKCOLOR, RGB(0x16, 0x1D, 0x27), 0);
        SendMessageW(g.ball_tip, TTM_SETTIPTEXTCOLOR, RGB(0xF4, 0xF1, 0xEA), 0);
        SetWindowTheme(g.ball_tip, L"", L"");
    }
    paint_ball();
    ShowWindow(g.ball, SW_SHOW);
    arm_hide_timer();
    SetTimer(g.ball, kProgressTimer, 150, nullptr);
    SetTimer(g.ball, kRefreshTimer, 60000, nullptr);
    start_refresh();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0)) {
        HWND document = GetAncestor(message.hwnd, GA_ROOT);
        if (document && (document == g.detail || document == g.report.hwnd)) {
            if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) {
                ShowWindow(document, SW_HIDE);
                continue;
            }
            if (IsDialogMessageW(document, &message)) continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    g.refresh = burndot::closing(g.refresh).state;
    g.scan_stop.store(true);
    if (g.worker.joinable()) g.worker.join();
    Snapshot* leftover = g.pending.exchange(nullptr);
    delete leftover;
    release_format(g.ball_font);
    release_format(g.ball_caption_font);
    release_format(g.title_font);
    release_format(g.hero_font);
    release_format(g.body_font);
    release_format(g.small_font);
    release_format(g.tag_font);
    g.panel_colors.clear();
    g.panel_surface.reset();
    g.ball_surface.reset();
    if (g.dwrite) g.dwrite->Release();
    if (g.d2d) g.d2d->Release();
    if (g.screen) ReleaseDC(nullptr, g.screen);
    if (g.icon) DestroyIcon(g.icon);
    if (g.edit_brush) DeleteObject(g.edit_brush);
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}

void write_inherited(HANDLE handle, const char* text) {
    if (!handle || handle == INVALID_HANDLE_VALUE || !text) return;
    DWORD written = 0;
    WriteFile(handle, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
}

}  // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    int argc = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (wide) LocalFree(wide);
    // Commands belong to burndot-cli.exe. This process never attaches a console
    // and never rebinds stdout. One WriteFile is only the hint, and only when the
    // parent already handed us a standard handle (a redirect). No message box.
    if (burndot::gui_exe_has_cli_args(argc)) {
        const HANDLE out_handle = GetStdHandle(STD_OUTPUT_HANDLE);
        const HANDLE err_handle = GetStdHandle(STD_ERROR_HANDLE);
        write_inherited(out_handle, burndot::kGuiCliHint);
        if (err_handle != out_handle) write_inherited(err_handle, burndot::kGuiCliHint);
        return 1;
    }
    return run_ui(instance);
}
