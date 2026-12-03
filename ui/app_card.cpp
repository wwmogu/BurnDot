// The card (panel): its view model, painting, placement, and the actions behind its controls.

#include "app.hpp"
#include "burndot/ball_readout.hpp"
#include "burndot/report.hpp"
#include "burndot/settings.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

namespace app {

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
        apply_ball(burndot::panel_opened(g.ball_state, ball_input()));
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
        apply_ball(burndot::panel_closed(g.ball_state, ball_input()));
    }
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

}  // namespace app
