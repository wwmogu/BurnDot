// The ball window's glue: performs the ball state's effects, places it on the monitors, and paints it.

#include "app.hpp"
#include "burndot/settings.hpp"

namespace app {

burndot::BallInput ball_input() {
    burndot::BallInput input;
    input.hovering = g.ball_ui.hovering;
    input.dragging = g.ball_ui.dragging;
    input.panel_open = g.panel_open;
    input.dialog_open = g.settings_ui.hwnd || g.choice_ui.hwnd;
    input.menu_open = g.menu_open;
    input.animate = ui::theme::client_animation();
    if (g.ball) {
        RECT window{};
        GetWindowRect(g.ball, &window);
        input.window_x = window.left;
        input.window_y = window.top;
    }
    return input;
}

void set_timer(UINT_PTR id, burndot::TimerOp op, UINT period_ms) {
    if (op == burndot::TimerOp::Start)
        SetTimer(g.ball, id, period_ms, nullptr);
    else if (op == burndot::TimerOp::Stop)
        KillTimer(g.ball, id);
}

// Take the new ball state, then perform its effects.
void apply_ball(const burndot::BallStep& step) {
    g.ball_state = step.state;
    if (!g.ball) return;
    const auto& e = step.effects;
    set_timer(kHideTimer, e.hide_timer, burndot::kBallHideDelayMs);
    set_timer(kDwellTimer, e.dwell_timer, burndot::kSnapDwellMs);
    set_timer(kAnimTimer, e.anim_timer, burndot::kBallAnimStepMs);
    if (e.move)
        move_ball(e.x, e.y, e.repaint);
    else if (e.repaint)
        paint_ball();
    if (e.remember_position) remember_position();
}

void show_ball_fully() { apply_ball(burndot::show_requested(g.ball_state, ball_input())); }

namespace {
struct OtherMonitors {
    HMONITOR current;
    burndot::MonitorRects rects;
};
BOOL CALLBACK collect_other_monitor(HMONITOR monitor, HDC, LPRECT, LPARAM param) {
    auto* others = reinterpret_cast<OtherMonitors*>(param);
    if (monitor == others->current) return TRUE;
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(monitor, &info))
        others->rects.push_back({info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right, info.rcMonitor.bottom});
    return TRUE;
}
}  // namespace

burndot::MonitorRects other_monitors(HMONITOR current) {
    OtherMonitors others{current, {}};
    EnumDisplayMonitors(nullptr, nullptr, collect_other_monitor, reinterpret_cast<LPARAM>(&others));
    return others.rects;
}

void release_ball() {
    if (!g.ball) return;
    POINT cursor{};
    GetCursorPos(&cursor);
    const HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    const auto work = work_of(monitor);
    RECT window{};
    GetWindowRect(g.ball, &window);
    const auto plan = burndot::plan_rest(work, other_monitors(monitor), window.left, window.top, ball_size_px(), 0);
    apply_ball(burndot::drag_ended(g.ball_state, plan));
}

void begin_half_hide() {
    if (!g.ball) return;
    const auto work = work_of(MonitorFromWindow(g.ball, MONITOR_DEFAULTTONEAREST));
    const auto hidden = burndot::half_hide_ball(work, g.ball_state.spot, ball_size_px());
    apply_ball(burndot::hide_elapsed(g.ball_state, ball_input(), hidden));
}

void end_dwell() {
    if (!g.ball) return;
    RECT window{};
    GetWindowRect(g.ball, &window);
    const HMONITOR monitor = MonitorFromWindow(g.ball, MONITOR_DEFAULTTONEAREST);
    const auto work = work_of(monitor);
    const auto plan = burndot::plan_rest(work, other_monitors(monitor), window.left, window.top, ball_size_px(),
                                         burndot::kSnapDwellMs);
    apply_ball(burndot::dwell_elapsed(g.ball_state, ball_input(), plan));
}

void move_ball(int x, int y, bool paint_after) {
    if (!g.ball) return;
    const int size = ball_size_px();
    SetWindowPos(g.ball, z_order(), x, y, size, size, SWP_NOACTIVATE);
    if (paint_after) paint_ball();
    if (g.panel_open) place_panel_window();
}

void remember_position() {
    g.settings_data.ball_x = g.ball_state.spot.x;
    g.settings_data.ball_y = g.ball_state.spot.y;
    if (g.data_dir.empty()) return;
    std::string error;
    burndot::save_settings(g.data_dir, g.settings_data, error);
}

void reset_position() {
    const HMONITOR monitor = monitor_for_ball();
    const auto home = burndot::default_ball(work_of(monitor), other_monitors(monitor), ball_size_px());
    apply_ball(burndot::position_reset(g.ball_state, ball_input(), home));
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
burndot::BallSpot place_ball_from_settings() {
    const HMONITOR monitor = monitor_for_saved_point();
    g.dpi = dpi_for_monitor(monitor);
    const auto work = work_of(monitor);
    const int size = ball_size_px();
    const auto others = other_monitors(monitor);
    if (g.settings_data.ball_x && g.settings_data.ball_y)
        return burndot::restore_ball(work, others, *g.settings_data.ball_x, *g.settings_data.ball_y, size);
    return burndot::default_ball(work, others, size);
}
void follow_monitors() {
    if (!g.ball) return;
    const auto spot = place_ball_from_settings();
    const auto hidden = burndot::half_hide_ball(work_of(monitor_for_ball()), spot, ball_size_px());
    const auto step = burndot::layout_changed(g.ball_state, spot, hidden);
    rebuild_fonts();
    apply_ball(step);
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
    const bool interactive =
        g.ball_ui.hovering || g.ball_ui.dragging || g.panel_open || g.ball_ui.down || !g.ball_state.hidden;
    const int alpha = burndot::opacity_for_state(g.settings_data.opacity_percent, interactive);
    ui::BallWindow::present(g.ball, g.screen, g.ball_surface.dc, size, alpha);
}

}  // namespace app
