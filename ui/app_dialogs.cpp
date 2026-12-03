// Scrollable dialogs, the report window, and the custom date range dialog.

#include "app.hpp"
#include "burndot/diagnose.hpp"
#include "burndot/i18n.hpp"
#include "burndot/report.hpp"
#include "burndot/version.hpp"

#include <shobjidl.h>

#include <filesystem>
#include <fstream>

namespace app {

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

// The report window shows exactly the text that Copy and Save put out: the scrubbed problem report.
void open_report() {
    const std::wstring text =
        widen(burndot::build_problem_report(g.stats, g.warnings, g.settings_data.language, "Windows"));
    g.report.translate = trw;
    g.report.show(g.ball, g.instance, text, dialog_style(), [](HWND hwnd, DWORD style, DWORD exstyle) {
        ScrollDialog placed;
        placed.hwnd = hwnd;
        placed.style = style;
        placed.exstyle = exstyle;
        place_dialog(placed, 560, 480);
    });
}

namespace {
// Asks where to save the report and writes it as UTF-8 text. False when cancelled or not written.
bool save_report(HWND owner, const std::wstring& text) {
    IFileSaveDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return false;
    const COMDLG_FILTERSPEC types[] = {{L"Text", L"*.txt"}};
    dialog->SetFileTypes(1, types);
    dialog->SetDefaultExtension(L"txt");
    dialog->SetFileName(L"burndot-problem-report.txt");
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
    std::filesystem::path path;
    if (SUCCEEDED(dialog->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)) && item) {
            PWSTR name = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name) {
                path = name;
                CoTaskMemFree(name);
            }
            item->Release();
        }
    }
    dialog->Release();
    if (path.empty()) return false;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const std::string bytes = narrow(text);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) {
        message_box(owner, trw("reportNotSaved"), MB_ICONWARNING);
        return false;
    }
    return true;
}
}  // namespace

void report_action(HWND hwnd, const std::wstring& text, int id) {
    switch (id) {
        case ui::ReportWindow::Copy:
            copy_wide(hwnd, text);
            message_box(hwnd, trw("copied"));
            break;
        case ui::ReportWindow::Save:
            save_report(hwnd, text);
            break;
        case ui::ReportWindow::OpenGitHub:
            // A blank new-issue page: the report goes in only when the person pastes it.
            ShellExecuteW(hwnd, L"open", widen(burndot::kReportIssueUrl).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        default:
            break;
    }
}

void relabel_documents() {
    g.report.relabel();
}

LRESULT CALLBACK choice_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (dialog_scroll_message(g.choice_ui, message, wparam, lparam)) return 0;
    if (message == WM_COMMAND && HIWORD(wparam) == BN_CLICKED) {
        g.dialog_result = LOWORD(wparam);
        g.dialog_done = true;
        return 0;
    }
    if (message == WM_CTLCOLOREDIT || message == WM_CTLCOLORSTATIC || message == WM_CTLCOLORLISTBOX)
        return ui::themed_field(wparam);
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
    // Destroying the owner (the card, on exit) destroys this dialog too; forget the handle so nothing
    // reaches a window that no longer exists.
    if (message == WM_DESTROY && g.choice_ui.hwnd == hwnd) g.choice_ui.hwnd = nullptr;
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
    ui::themed_caption(g.choice_ui.hwnd);
    ui::set_app_icons(g.choice_ui.hwnd);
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

}  // namespace app
