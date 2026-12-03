#include "app.hpp"
#include "burndot/paths.hpp"
#include "burndot/settings.hpp"
#include "burndot/skin.hpp"
#include "burndot/skin_store.hpp"
#include "burndot/version.hpp"

#include <cwchar>

namespace app {

App g;
const ui::DialogStyle& dialog_style() {
    static ui::DialogStyle style{};
    style = {g.d2d, [] { return g.small_font; }};
    return style;
}

int scale_at(int dip, UINT dpi) { return ui::pixels(dip, dpi); }
int scale(int dip) { return scale_at(dip, g.ball ? ui::window_dpi(g.ball) : g.dpi); }

const wchar_t* font_family() { return ui::theme::family(g.settings_data.language == "zh"); }
std::wstring trw(const char* id) { return widen(ui::ui_string(g.settings_data.language, id)); }

HMONITOR monitor_for_ball() {
    if (g.ball) return MonitorFromWindow(g.ball, MONITOR_DEFAULTTONEAREST);
    POINT cursor{};
    GetCursorPos(&cursor);
    return MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
}

HWND z_order() { return g.settings_data.always_on_top ? HWND_TOPMOST : HWND_NOTOPMOST; }

void message_box(HWND owner, const std::wstring& text, UINT flags) {
    MessageBoxW(owner, text.c_str(), trw("title").c_str(), flags);
}

int ball_size_px() { return std::max(scale(kBallDip), 1); }

namespace {

using SetPreferredAppMode = int(WINAPI*)(int);
using FlushMenuThemes = void(WINAPI*)();
SetPreferredAppMode set_app_mode = nullptr;
FlushMenuThemes flush_menu_themes = nullptr;

// Native menus take the palette's mode (uxtheme ordinal 135: 2 forces dark, 3 forces light).
void theme_menus() {
    if (set_app_mode) set_app_mode(ui::theme::light() ? 3 : 2);
    if (flush_menu_themes) flush_menu_themes();
}

void theme_ball_tip() {
    if (!g.ball_tip) return;
    SendMessageW(g.ball_tip, TTM_SETTIPBKCOLOR, ui::theme::colorref(ui::Role::Surface), 0);
    SendMessageW(g.ball_tip, TTM_SETTIPTEXTCOLOR, ui::theme::colorref(ui::Role::Ink), 0);
}

// The palette the Theme setting asks for. Only Follow system reads the Windows app mode.
bool theme_wanted_light() {
    return burndot::theme_is_light(burndot::theme_choice_from_name(g.settings_data.theme),
                                   ui::theme::system_prefers_light());
}

// Colours are read per paint, so dropping cached brushes and repainting every window shows new colours.
void repaint_colors() {
    theme_ball_tip();
    g.panel_colors.clear();
    for (HWND window : {g.detail, g.choice_ui.hwnd, g.report.hwnd, g.settings_ui.hwnd}) {
        if (!window) continue;
        ui::themed_caption(window);
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    }
    paint_ball();
    if (g.panel_open) paint_panel();
}

}  // namespace

void load_skin_setting() {
    const auto id = burndot::local_skin_id(g.settings_data.skin);
    if (id.empty()) {
        g.skin = burndot::builtin_skin(burndot::skin_from_id(g.settings_data.skin));
        return;
    }
    // On any failure BITE is shown. Settings reads the file again when it opens and names the reason.
    auto loaded = burndot::load_local_skin(g.data_dir, id);
    g.skin = loaded.ok() ? loaded.skin->skin : burndot::builtin_skin();
}

// The Theme or Skin setting changed, or Windows announced a change of the light or dark app mode.
// The skin's sizes are read per paint like its colours, so the repaint also re-measures.
void apply_theme() {
    const bool light = theme_wanted_light();
    if (light == ui::theme::light() && g.skin == ui::theme::skin) return;
    ui::theme::use_skin(g.skin);
    ui::theme::use_light(light);
    theme_menus();
    repaint_colors();
}

namespace {

// Sent by a second burndot.exe from the same program folder before it quits.
UINT show_card_message() {
    static const UINT message = RegisterWindowMessageW(L"BurnDot.ShowCard");
    return message;
}

}  // namespace

LRESULT CALLBACK ball_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message != 0 && message == show_card_message()) {
        ShowWindow(g.ball, SW_SHOW);
        if (g.panel_open)
            SetForegroundWindow(g.panel);
        else
            show_panel(true);
        return 0;
    }
    switch (message) {
        case WM_RBUTTONUP:
            show_menu(hwnd, false);
            return 0;
        case WM_SYSCOLORCHANGE:
            // The system colours changed, for example another high contrast theme was chosen.
            repaint_colors();
            return 0;
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            if (message == WM_SETTINGCHANGE && lparam &&
                std::wcscmp(reinterpret_cast<const wchar_t*>(lparam), L"ImmersiveColorSet") == 0) {
                apply_theme();
                return 0;
            }
            // High contrast was switched on or off: it replaces the palette with system colours.
            if (message == WM_SETTINGCHANGE && wparam == SPI_SETHIGHCONTRAST) {
                repaint_colors();
                return 0;
            }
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
            const HMONITOR monitor = monitor_for_ball();
            const auto work = work_of(monitor);
            const auto& now = g.ball_state.spot;
            const auto spot = burndot::restore_ball(work, other_monitors(monitor), now.x, now.y, ball_size_px());
            apply_ball(
                burndot::layout_changed(g.ball_state, spot, burndot::half_hide_ball(work, spot, ball_size_px())));
            return 0;
        }
        case WM_TIMER:
            if (wparam == kAnimTimer)
                apply_ball(burndot::animation_tick(g.ball_state, ball_input(), burndot::kBallAnimStepMs));
            else if (wparam == kHideTimer)
                begin_half_hide();
            else if (wparam == kDwellTimer)
                end_dwell();
            else if (wparam == kIdleTimer)
                apply_ball(burndot::idle_elapsed(g.ball_state, ball_input()));
            else if (wparam == kFadeTimer)
                fade_ball_tick();
            else if (wparam == kProgressTimer) {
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

namespace {

struct RunningBall {
    std::wstring exe;
    HWND found = nullptr;
};

BOOL CALLBACK find_running_ball(HWND hwnd, LPARAM data) {
    auto& search = *reinterpret_cast<RunningBall*>(data);
    wchar_t klass[32]{};
    if (!GetClassNameW(hwnd, klass, 32) || std::wcscmp(klass, L"BurnDotBall") != 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return TRUE;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return TRUE;
    std::wstring path(32768, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    const bool named = QueryFullProcessImageNameW(process, 0, path.data(), &length) != 0;
    CloseHandle(process);
    if (named && CompareStringOrdinal(path.c_str(), static_cast<int>(length), search.exe.c_str(),
                                      static_cast<int>(search.exe.size()), TRUE) == CSTR_EQUAL) {
        search.found = hwnd;
        return FALSE;
    }
    return TRUE;
}

// One burndot.exe per program folder (see single_instance_name). Returns true when another copy
// from this folder is already running: it is asked to show its card, and this process quits.
bool hand_off_to_running_copy() {
    const auto exe = burndot::executable_path();
    if (exe.empty()) return false;
    const std::wstring name = widen(burndot::single_instance_name(exe.parent_path()));
    // The first copy keeps its handle open until it exits; Windows then removes the mutex.
    HANDLE mutex = CreateMutexW(nullptr, FALSE, name.c_str());
    if (!mutex || GetLastError() != ERROR_ALREADY_EXISTS) return false;
    CloseHandle(mutex);
    RunningBall search{exe.wstring()};
    EnumWindows(find_running_ball, reinterpret_cast<LPARAM>(&search));
    // No ball yet (the other copy is still on its first-run question): just quit.
    if (search.found) {
        DWORD pid = 0;
        GetWindowThreadProcessId(search.found, &pid);
        AllowSetForegroundWindow(pid);
        PostMessageW(search.found, show_card_message(), 0, 0);
    }
    return true;
}

}  // namespace

int run_ui(HINSTANCE instance) {
    g.instance = instance;
    if (hand_off_to_running_copy()) return 0;
    enable_dpi_awareness();
    g.dpi = dpi_for_monitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    // Settings are not loaded yet, so the first-run question follows the system; choose_data_dir()
    // loads the Theme setting and the palette is set again below.
    ui::theme::use_light(theme_wanted_light());
    if (HMODULE themes = LoadLibraryW(L"uxtheme.dll")) {
        set_app_mode = ui::function_cast<SetPreferredAppMode>(GetProcAddress(themes, MAKEINTRESOURCEA(135)));
        flush_menu_themes = ui::function_cast<FlushMenuThemes>(GetProcAddress(themes, MAKEINTRESOURCEA(136)));
        theme_menus();
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    register_classes();
    choose_data_dir();
    load_skin_setting();
    ui::theme::use_skin(g.skin);
    ui::theme::use_light(theme_wanted_light());
    theme_menus();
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
    g.ball_state.spot = place_ball_from_settings();
    const int size = ball_size_px();
    g.ball_ui.begin_drag = [](HWND) { apply_ball(burndot::drag_started(g.ball_state, ball_input())); };
    g.ball_ui.enter = [] { apply_ball(burndot::pointer_entered(g.ball_state, ball_input())); };
    g.ball_ui.leave = [] { apply_ball(burndot::pointer_left(g.ball_state, ball_input())); };
    g.ball_ui.click = [] { show_panel(!g.panel_open); };
    g.ball_ui.move = [](int x, int y) { move_ball(x, y, true); };
    g.ball_ui.drop = release_ball;
    g.ball_ui.repaint = paint_ball;
    g.ball_ui.app_proc = ball_proc;
    g.ball = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"BurnDotBall", trw("title").c_str(),
                             WS_POPUP, g.ball_state.spot.x, g.ball_state.spot.y, size, size, nullptr, nullptr, instance,
                             &g.ball_ui);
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
        theme_ball_tip();
        SetWindowTheme(g.ball_tip, L"", L"");
    }
    paint_ball();
    ShowWindow(g.ball, SW_SHOW);
    apply_ball(burndot::ball_started(g.ball_state, ball_input()));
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
    release_format(g.strong_font);
    release_format(g.icon_font);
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

}  // namespace app

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    // DLLs loaded at run time (COM, WIC, Direct2D helpers) come from System32 only, never from the
    // folder the zip was extracted to. Imports resolved before WinMain are covered by
    // /DEPENDENTLOADFLAG in CMakeLists.txt.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    int argc = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (wide) LocalFree(wide);
    // Commands belong to burndot-cli.exe. This process never attaches a console
    // and never rebinds stdout. One WriteFile is only the hint, and only when the
    // parent already handed us a standard handle (a redirect). No message box.
    if (burndot::gui_exe_has_cli_args(argc)) {
        const HANDLE out_handle = GetStdHandle(STD_OUTPUT_HANDLE);
        const HANDLE err_handle = GetStdHandle(STD_ERROR_HANDLE);
        app::write_inherited(out_handle, burndot::kGuiCliHint);
        if (err_handle != out_handle) app::write_inherited(err_handle, burndot::kGuiCliHint);
        return 1;
    }
    return app::run_ui(instance);
}
