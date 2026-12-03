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

burndot::PanelModelInput make_model_input(burndot::PanelPeriod view) {
    int week_start = 0;
    burndot::parse_week_start(g.settings_data.start_of_week, week_start);
    const auto span = burndot::period_span(view, g.summary.anchor, week_start, g.custom_from, g.custom_until);
    burndot::PanelModelInput input;
    input.viewed = burndot::summarize_span(g.summary.daily, span);
    input.today = g.summary.today;
    input.week = g.summary.week;
    input.pace = g.summary.pace;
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

void measure_card_height() {
    const int avail = card_avail_dip();
    const auto natural = [&](burndot::PanelPeriod view) {
        return burndot::layout_panel(burndot::build_panel_model(make_model_input(view)), -1, avail, g.inactive_open)
            .height;
    };
    using burndot::PanelPeriod;
    g.card_fixed_height = burndot::stable_card_height(
        {natural(PanelPeriod::Today), natural(PanelPeriod::ThisWeek), natural(PanelPeriod::ThisMonth)}, avail);
}

void prepare_card() {
    g.panel_model = burndot::build_panel_model(make_model_input(g.view));
    const int expanded = g.expanded == 0 ? -1 : g.expanded - 1;
    if (g.card_fixed_height <= 0) measure_card_height();
    g.card_layout =
        burndot::layout_panel(g.panel_model, expanded, card_avail_dip(), g.inactive_open, g.card_fixed_height);
    g.card.layout(g.card_layout);
}

const char* cost_mode_key(const std::string& mode) {
    return mode == "display" ? "segLogged" : mode == "calculate" ? "segTable" : "segAuto";
}

std::wstring inactive_label() {
    auto label = trw("inactiveCount");
    const auto pos = label.find(L"{n}");
    if (pos != std::wstring::npos) label.replace(pos, 3, std::to_wstring(g.card_layout.inactive_count));
    return label;
}

// The accessible name, role, value and state of a card control; an empty name leaves it out.
ui::AccessItem describe_control(int id) {
    ui::AccessItem item;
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
        case Header:
            key = "dragHandle";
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
        case CostMode:
            // A menu button: its name is what it sets, its value the mode in use.
            item.name = trw("costMode");
            item.role = ROLE_SYSTEM_BUTTONMENU;
            item.value = trw(cost_mode_key(g.settings_data.cost_mode));
            return item;
        case Inactive:
            item.name = inactive_label();
            item.state = g.card_layout.inactive_open ? STATE_SYSTEM_EXPANDED : STATE_SYSTEM_COLLAPSED;
            return item;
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
    if (row >= 0 && static_cast<std::size_t>(row) < g.panel_model.rows.size() &&
        id < static_cast<int>(burndot::PanelHit::Details)) {
        const auto& model_row = g.panel_model.rows[static_cast<std::size_t>(row)];
        item.name = trw(model_row.label_key);
        if (model_row.show_numbers) {
            std::int64_t total = 0;
            for (const auto& other : g.panel_model.rows) total += std::max<std::int64_t>(other.tokens, 0);
            if (total > 0 && burndot::row_active(model_row)) {
                item.name += L" ";
                item.name += widen(burndot::token_share_text(model_row.tokens, total));
            }
            item.name += L" ";
            item.name += widen(grouped(model_row.tokens));
            item.name += L" ";
            item.name += widen(money_short(model_row.cost));
        }
        item.state = g.expanded == row + 1 ? STATE_SYSTEM_EXPANDED : STATE_SYSTEM_COLLAPSED;
        return item;
    }
    const int notice = id - static_cast<int>(burndot::PanelHit::NoticeBase);
    if (notice >= 0 && static_cast<std::size_t>(notice) < g.panel_model.notices.size()) {
        item.name = widen(
            burndot::notice_text(g.panel_model.notices[static_cast<std::size_t>(notice)], g.settings_data.language));
        return item;
    }
    if (key) item.name = trw(key);
    return item;
}

void paint_panel() {
    if (!g.panel || !g.panel_open || g.refresh.closing || !g.d2d) return;
    prepare_card();
    // The card keeps one height (measure_card_height) while it is open. When a finished scan or a new
    // screen changes it, resize and place the window again; that paints.
    if (g.card_layout.height != g.card_placed_height && g.ball) {
        place_panel_window();
        return;
    }
    // The panel is one HWND. Include its keyboard target in the accessible
    // window name until individual painted children have fragment providers.
    const int focus = g.card.input.focus;
    std::wstring title = ball_sentence(g.panel_model);
    const auto focused = describe_control(focus);
    if (!focused.name.empty()) {
        std::wstring target = focused.name;
        if (!focused.value.empty()) target += L": " + focused.value;
        title = target + L" · " + title;
    }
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
        g.pixel_text.release();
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
                   {{g.body_font, g.small_font, g.tag_font}, g.title_font, g.hero_font, g.strong_font, g.icon_font},
                   &g.pixel_text);

    HRESULT end = g.panel_target->EndDraw();

    if (FAILED(end)) {
        g.panel_colors.clear();
        g.pixel_text.release();
        g.panel_surface.reset();
        return;
    }
    POINT origin{window.left, window.top};
    SIZE size{width, height};
    POINT source{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(g.panel, g.screen, &origin, &size, g.panel_surface.dc, &source, 0, &blend, ULW_ALPHA);
    g.card.publish_access(g.panel, ball_sentence(g.panel_model), describe_control);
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
    g.card_placed_height = g.card_layout.height;
    const auto placed = burndot::place_panel(work, ball.left, ball.top, ball.right - ball.left, width, height, gap);
    SetWindowPos(g.panel, z_order(), placed.outer.x, placed.outer.y, placed.outer.w, placed.outer.h, SWP_NOACTIVATE);
    if (g.panel_open) paint_panel();
}
void show_panel(bool open) {
    g.panel_open = open;
    if (!g.panel) return;
    if (open) {
        apply_ball(burndot::panel_opened(g.ball_state, ball_input()));
        measure_card_height();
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

// The cost-mode menu button: a native menu of the three modes with the one in use checked, opened
// under the control so that it lands in the same place from the mouse and from the keyboard.
void choose_cost_mode(HWND hwnd) {
    static const char* const modes[] = {"auto", "calculate", "display"};
    HMENU menu = CreatePopupMenu();
    UINT current = 1;
    for (UINT i = 0; i < 3; ++i) {
        AppendMenuW(menu, MF_STRING, i + 1, trw(cost_mode_key(modes[i])).c_str());
        if (g.settings_data.cost_mode == modes[i]) current = i + 1;
    }
    CheckMenuRadioItem(menu, 1, 3, current, MF_BYCOMMAND);
    POINT point;
    GetCursorPos(&point);
    UINT align = TPM_LEFTALIGN;
    for (const auto& box : g.card_layout.focus) {
        if (box.id != static_cast<int>(burndot::PanelHit::CostMode)) continue;
        RECT window{};
        GetWindowRect(g.panel, &window);
        point.x = window.left + scale(box.rect.right() + kShadow);
        point.y = window.top + scale(box.rect.bottom() + kShadow);
        align = TPM_RIGHTALIGN;
    }
    SetForegroundWindow(hwnd);
    g.menu_open = true;
    const int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | align | TPM_TOPALIGN, point.x, point.y,
                                       0, hwnd, nullptr);
    g.menu_open = false;
    DestroyMenu(menu);
    g.card.input.press = g.card.input.hover = 0;
    paint_panel();
    if (command < 1 || command > 3) return;
    const char* mode = modes[command - 1];
    if (g.settings_data.cost_mode == mode) return;
    g.settings_data.cost_mode = mode;
    if (!g.data_dir.empty()) {
        std::string error;
        burndot::save_settings(g.data_dir, g.settings_data, error);
    }
    start_refresh();
}

void activate_panel(HWND hwnd, int hit) {
    using Hit = burndot::PanelHit;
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
    } else if (hit == static_cast<int>(Hit::CostMode)) {
        choose_cost_mode(hwnd);
    } else if (hit == static_cast<int>(Hit::Inactive)) {
        g.inactive_open = !g.inactive_open;
        place_panel_window();
    } else if (hit >= 20 && hit < 20 + burndot::kSourceCount) {
        const int row = hit - 19;
        g.expanded = g.expanded == row ? 0 : row;
        place_panel_window();
    } else if (hit == 30 || hit == 31 || hit == 32 || hit == 33) {
        // A failed scan offers Report a problem; the other notices and Sources open Settings > Sources.
        const int notice = hit - static_cast<int>(Hit::NoticeBase);
        const bool failed = hit != static_cast<int>(Hit::ShowFolders) && notice >= 0 &&
                            static_cast<std::size_t>(notice) < g.panel_model.notices.size() &&
                            g.panel_model.notices[static_cast<std::size_t>(notice)].kind ==
                                burndot::NoticeKind::ScanFailed;
        if (failed)
            open_report();
        else
            edit_settings(ui::SettingsWindow::Tab::Sources);
    }
}

}  // namespace app
