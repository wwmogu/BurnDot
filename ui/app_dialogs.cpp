// Scrollable dialogs, the details and report windows, and the custom date range dialog.

#include "app.hpp"
#include "burndot/diagnose.hpp"
#include "burndot/i18n.hpp"
#include "burndot/report.hpp"
#include "burndot/version.hpp"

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

std::wstring detail_text() {
    std::string text;
    if (g.refresh.loading) {
        text += burndot::tr(g.settings_data.language, "scanStillRunning");
        text += "\r\n\r\n";
    }
    // Scrubbed like a problem report: this text is shown and copied, and a copy is often pasted in public.
    text += burndot::format_diagnose_scrubbed(g.stats, g.warnings, g.settings_data.language);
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
    ui::themed_caption(g.detail);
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
