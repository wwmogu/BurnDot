// The ball window's glue: performs the ball state's effects, places it on the monitors, and paints it.

#include "app.hpp"
#include "burndot/settings.hpp"

namespace app {

burndot::BallInput ball_input() {
    burndot::BallInput input;
    input.hovering = g.ball_ui.hovering;
    input.dragging = g.ball_ui.dragging || g.pair_dragging;
    input.panel_open = g.panel_open;
    input.dialog_open = g.settings_ui.hwnd || g.details_ui.hwnd || g.choice_ui.hwnd;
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
    set_timer(kIdleTimer, e.idle_timer, static_cast<UINT>(e.idle_ms));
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

namespace {
bool dragging_now() { return g.ball_ui.dragging || g.pair_dragging; }

void capture_card_offset() {
    if (!g.panel_open || !g.panel || !g.ball) return;
    RECT ball{}, card{};
    GetWindowRect(g.ball, &ball);
    GetWindowRect(g.panel, &card);
    g.card_offset = {card.left - ball.left, card.top - ball.top};
}
}  // namespace

void press_ball() { apply_ball(burndot::drag_started(g.ball_state, ball_input())); }

void begin_pair_drag() {
    if (!g.ball) return;
    g.pair_dragging = true;
    apply_ball(burndot::drag_started(g.ball_state, ball_input()));
    RECT ball{};
    GetWindowRect(g.ball, &ball);
    g.pair_ball_origin = {ball.left, ball.top};
    g.pair_last = {0, 0};
    capture_card_offset();
}

void move_pair(int dx, int dy) {
    if (!g.pair_dragging) return;
    g.pair_last = {dx, dy};
    move_ball(g.pair_ball_origin.x + dx, g.pair_ball_origin.y + dy, true);
}

void end_pair_drag() {
    if (!g.pair_dragging) return;
    release_ball();
}

void card_dpi_changed() {
    if (g.pair_dragging)
        capture_card_offset();
    else if (g.panel_open)
        place_panel_window();
}

void ball_dpi_changed(UINT dpi) {
    g.dpi = dpi;
    rebuild_fonts();
    if (dragging_now()) {
        // Keep the grabbed point under the pointer: resize around it, then measure the rest of the drag
        // from here. The ball is placed for good on drop.
        POINT cursor{};
        GetCursorPos(&cursor);
        RECT window{};
        GetWindowRect(g.ball, &window);
        const int old_size = std::max<int>(window.right - window.left, 1);
        const int size = ball_size_px();
        const int x = cursor.x - MulDiv(cursor.x - window.left, size, old_size);
        const int y = cursor.y - MulDiv(cursor.y - window.top, size, old_size);
        SetWindowPos(g.ball, nullptr, x, y, size, size, SWP_NOACTIVATE | SWP_NOZORDER);
        if (g.ball_ui.dragging) g.ball_ui.rebase_drag(g.ball);
        if (g.pair_dragging) {
            g.pair_ball_origin = {x - g.pair_last.x, y - g.pair_last.y};
            capture_card_offset();
        } else if (g.panel_open) {
            place_panel_window();
        }
        paint_ball();
        return;
    }
    const HMONITOR monitor = monitor_for_ball();
    const auto work = work_of(monitor);
    const auto& now = g.ball_state.spot;
    const auto spot = burndot::restore_ball(work, other_monitors(monitor), now.x, now.y, ball_size_px());
    apply_ball(burndot::layout_changed(g.ball_state, spot, burndot::half_hide_ball(work, spot, ball_size_px())));
}

void release_ball() {
    if (!g.ball) return;
    // A drag from the card rests the ball on the monitor under the ball, not under the pointer.
    const bool from_card = g.pair_dragging;
    g.pair_dragging = false;
    POINT cursor{};
    GetCursorPos(&cursor);
    const HMONITOR monitor = from_card ? MonitorFromWindow(g.ball, MONITOR_DEFAULTTONEAREST)
                                       : MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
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
    if (!g.panel_open) return;
    // Dragged by the ball, the card is placed again at every step (it may change sides). Dragged by its
    // own header, it keeps its side and offset, so it does not jump from under the pointer; on drop it
    // is placed again.
    if (g.pair_dragging)
        SetWindowPos(g.panel, nullptr, x + g.card_offset.x, y + g.card_offset.y, 0, 0,
                     SWP_NOACTIVATE | SWP_NOSIZE | SWP_NOZORDER);
    else
        place_panel_window();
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

std::wstring ball_sentence(const burndot::PanelModel& model) {
    return widen(burndot::ball_sentence(model, g.settings_data.language, narrow(ui::ball_value_text(model)),
                                        narrow(age_text())));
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
    g.panel_model.ball_tucked = burndot::ball_tucked(g.ball_state);
    g.panel_model.ball_tucked_edge = g.ball_state.spot.edge;
    const burndot::PanelModel& model = g.panel_model;
    ui::BallWindow::paint(*rt, model, g.ball_font, g.ball_caption_font, ui::ball_value_text(model),
                          trw(model.ball_caption_key), g.pixel_text,
                          std::string_view(g.settings_data.language).starts_with("zh"));
    HRESULT end = rt->EndDraw();
    publish_ball_text(ball_sentence(model));
    ui::access_publish(g.ball, ball_sentence(model), ROLE_SYSTEM_PUSHBUTTON, {});

    if (FAILED(end)) {
        g.pixel_text.release();
        g.ball_surface.reset();
        return;
    }
    // Keyboard focus does not count: the ball is activated when it is shown at start and whenever it is
    // clicked, and keeps the focus after the pointer leaves, so counting it kept the ball opaque for good.
    const bool interactive = g.ball_ui.hovering || g.ball_ui.dragging || g.pair_dragging || g.panel_open ||
                             g.ball_ui.down || g.menu_open || ui::theme::high_contrast();
    const bool resting = g.ball_state.hidden || g.ball_state.idle;
    const int target = burndot::ball_opacity(g.settings_data.opacity_percent, interactive, resting);
    // Fading out takes kBallFadeMs; coming back is at once. Without Windows animations it jumps.
    if (target >= g.ball_alpha || !ui::theme::client_animation()) {
        g.ball_alpha = target;
        g.fading = false;
        KillTimer(g.ball, kFadeTimer);
    } else if (!g.fading || g.fade_to != target) {
        g.fade_from = g.ball_alpha;
        g.fade_to = target;
        g.fade_elapsed = 0;
        g.fading = true;
        SetTimer(g.ball, kFadeTimer, burndot::kBallAnimStepMs, nullptr);
    }
    ui::BallWindow::present(g.ball, g.screen, g.ball_surface.dc, size, g.ball_alpha);

    // A failure or the Attention sign that was not there before wakes an idle ball for a while. A scan in
    // progress shows its own face; the look before and after it is what counts.
    if (model.ball != burndot::BallVisual::Scanning && model.ball != burndot::BallVisual::Refreshing) {
        const bool alert = model.ball == burndot::BallVisual::Failed || model.ball == burndot::BallVisual::Attention;
        const bool raise = alert && model.ball != g.last_ball_visual;
        g.last_ball_visual = model.ball;
        if (raise) apply_ball(burndot::alert_raised(g.ball_state, ball_input()));
    }
}

void fade_ball_tick() {
    if (!g.ball || !g.fading || !g.ball_surface.dc) {
        g.fading = false;
        if (g.ball) KillTimer(g.ball, kFadeTimer);
        return;
    }
    g.fade_elapsed += burndot::kBallAnimStepMs;
    if (g.fade_elapsed >= burndot::kBallFadeMs) {
        g.ball_alpha = g.fade_to;
        g.fading = false;
        KillTimer(g.ball, kFadeTimer);
    } else {
        g.ball_alpha = burndot::ease_position(g.fade_from, g.fade_to, g.fade_elapsed, burndot::kBallFadeMs);
    }
    ui::BallWindow::present(g.ball, g.screen, g.ball_surface.dc, ball_size_px(), g.ball_alpha);
}

}  // namespace app
