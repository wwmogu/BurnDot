// First run, the data folder choice, and applying the Settings dialog.

#include "app.hpp"
#include "burndot/paths.hpp"
#include "burndot/settings.hpp"
#include "burndot/time.hpp"

namespace app {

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
    // A change that alters what the scan reports, or a new data folder, scans again; the rest repaints.
    const bool rescan = burndot::settings_need_rescan(g.settings_data, draft) || directory != g.data_dir;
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
    const bool agy_toggled = draft.antigravity_quota != g.settings_data.antigravity_quota;
    const bool codex_toggled = draft.codex_quota != g.settings_data.codex_quota;
    const bool claude_toggled = draft.claude_quota != g.settings_data.claude_quota;
    g.settings_data = draft;
    if (agy_toggled) agy_setting_changed(draft.antigravity_quota);
    if (codex_toggled) codex_setting_changed(draft.codex_quota);
    if (claude_toggled) claude_setting_changed(draft.claude_quota);
    rebuild_fonts();
    if (!g.data_dir.empty()) {
        std::string write_error;
        burndot::save_settings(g.data_dir, g.settings_data, write_error);
    }
    if (g.settings_data.language != language_before) relabel_documents();
    load_skin_setting();
    apply_theme();
    SetWindowPos(g.ball, z_order(), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (g.panel) SetWindowPos(g.panel, z_order(), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    paint_ball();
    if (g.panel_open) paint_panel();
    // Language and theme show at once; new numbers come with the scan.
    g.details_ui.refresh();
    if (rescan) start_refresh();
    return true;
}

void prices_changed(const std::filesystem::path&) {
    // Settings writes prices only to the applied data folder, which is g.data_dir already.
    start_refresh();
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
    ui::themed_caption(g.choice_ui.hwnd);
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
        g.settings_data.opacity_percent = burndot::Settings{}.opacity_percent;
}

ui::kit::Fonts settings_fonts() { return {g.body_font, g.strong_font, g.small_font}; }

void settings_closed() {
    if (!g.ball || !IsWindow(g.ball)) return;  // closing with the app
    apply_ball(burndot::dialog_closed(g.ball_state, ball_input()));
    if (g.panel_open) paint_panel();
}

// Settings is modeless: the ball and the card stay usable while it is open. It opens beside the ball and
// the open card, so that it never covers them.
void settings_rescan() {
    probe_agy(true);
    probe_codex(true);
    probe_claude(true);
    start_refresh();
}

void edit_settings(std::optional<ui::SettingsWindow::Tab> start) {
    RECT anchor{};
    GetWindowRect(g.ball, &anchor);
    RECT card{};
    if (g.panel_open && g.panel && GetWindowRect(g.panel, &card)) UnionRect(&anchor, &anchor, &card);
    g.settings_ui.show(g.ball, anchor, monitor_for_ball(), dialog_style(), g.settings_data, g.data_dir, g.stats,
                       g.warnings,
                       {persist_settings, pick_folder, prices_changed, settings_fonts, settings_closed, settings_rescan,
                        age_text, open_report, agy_status_text, codex_status_text, claude_status_text},
                       start);
}

ui::DetailsWindow::Fonts details_fonts() { return {{g.body_font, g.strong_font, g.small_font}, g.hero_font}; }

void open_details() {
    RECT anchor{};
    GetWindowRect(g.ball, &anchor);
    RECT card{};
    if (g.panel_open && g.panel && GetWindowRect(g.panel, &card)) UnionRect(&anchor, &anchor, &card);
    // Closing it wakes the ball as closing Settings does.
    g.details_ui.show(g.ball, anchor, monitor_for_ball(), dialog_style(), g.settings_data, g.analysis, g.stats,
                      {details_fonts, settings_closed});
}

}  // namespace app
