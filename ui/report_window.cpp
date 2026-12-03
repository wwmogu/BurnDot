#include "report_window.hpp"
#include "native_properties.hpp"
#include "action_strip.hpp"
#include "theme.hpp"
namespace ui {
namespace {
void layout(HWND hwnd, HWND edit) {
    RECT r{};
    GetClientRect(hwnd, &r);
    const auto dpi = window_dpi(hwnd);
    const int h = pixels(36, dpi);
    const int pad = pixels(12, dpi), width = std::max<int>(1, r.right - 2 * pad);
    const int y = std::max(1, static_cast<int>(r.bottom) - h - pad);
    MoveWindow(edit, pad, pad, width, std::max(1, y - pad), TRUE);
    MoveWindow(GetDlgItem(hwnd, ActionStrip::control_id), pad, y, width, h, TRUE);
}
}  // namespace
void ReportWindow::show(HWND owner, HINSTANCE instance, const std::wstring& text, const DialogStyle& style,
                        void (*place)(HWND, DWORD, DWORD)) {
    if (!hwnd) {
        const DWORD flags = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
                    ex = WS_EX_TOPMOST | WS_EX_DLGMODALFRAME;
        hwnd = CreateWindowExW(ex, L"BurnDotReport", translate("reportProblem").c_str(), flags, 0, 0, 100, 100,
                               owner, nullptr, instance, this);
        if (!hwnd) return;
        themed_caption(hwnd);
        place(hwnd, flags, ex);
        edit = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_WANTRETURN, 0, 0, 1, 1,
            hwnd, reinterpret_cast<HMENU>(1), instance, nullptr);
        SendMessageW(edit, EM_SETLIMITTEXT, 1024 * 1024, 0);
        font = CreateFontW(-pixels(15, window_dpi(hwnd)), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        ActionStrip::create(hwnd, style, 2, {translate("copy"), translate("openIssue"), translate("close")});
        layout(hwnd, edit);
    }
    SetWindowTextW(edit, text.c_str());
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
}
LRESULT CALLBACK ReportWindow::proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* self = reinterpret_cast<ReportWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self) switch (msg) {
            case WM_CTLCOLOREDIT:
                return themed_field(wp);
            case WM_ERASEBKGND:
                return erase_dialog(window, wp);
            case WM_DPICHANGED: {
                suggested_rect(window, lp);
                if (self->font) DeleteObject(self->font);
                self->font = CreateFontW(-pixels(15, window_dpi(window)), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                         DEFAULT_PITCH, L"Segoe UI");
                if (self->edit) {
                    SendMessageW(self->edit, WM_SETFONT, reinterpret_cast<WPARAM>(self->font), TRUE);
                    layout(window, self->edit);
                }
                return 0;
            }
            case WM_SIZE:
                if (self->edit) layout(window, self->edit);
                return 0;
            case WM_COMMAND:
                if (HIWORD(wp) != BN_CLICKED) break;
                if (LOWORD(wp) == 4 || (LOWORD(wp) == IDCANCEL && !lp))
                    ShowWindow(window, SW_HIDE);
                else if (LOWORD(wp) == 2 || LOWORD(wp) == 3)
                    self->action(window, self->edit, LOWORD(wp));
                return 0;
            case WM_CLOSE:
                ShowWindow(window, SW_HIDE);
                return 0;
            case WM_NCDESTROY:
                if (self->font) DeleteObject(self->font);
                self->font = nullptr;
                self->hwnd = self->edit = nullptr;
                break;
        }
    return DefWindowProcW(window, msg, wp, lp);
}
}  // namespace ui
