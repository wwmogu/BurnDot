#include "report_window.hpp"
#include "native_properties.hpp"
#include "action_strip.hpp"
#include "theme.hpp"
namespace ui {
namespace {
constexpr int kPad = 12, kHintHeight = 44, kStripHeight = 36;
void layout(HWND hwnd, HWND edit) {
    RECT r{};
    GetClientRect(hwnd, &r);
    const auto dpi = window_dpi(hwnd);
    const int h = pixels(kStripHeight, dpi), pad = pixels(kPad, dpi), top = pixels(kPad + kHintHeight, dpi);
    const int width = std::max<int>(1, r.right - 2 * pad);
    const int y = std::max(1, static_cast<int>(r.bottom) - h - pad);
    MoveWindow(edit, pad, top, width, std::max(1, y - pad - top), TRUE);
    MoveWindow(GetDlgItem(hwnd, ActionStrip::control_id), pad, y, width, h, TRUE);
}
HFONT make_font(HWND hwnd) {
    return CreateFontW(-pixels(15, window_dpi(hwnd)), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}
std::wstring text_of(HWND edit) {
    std::wstring text(static_cast<std::size_t>(GetWindowTextLengthW(edit)) + 1, L'\0');
    text.resize(static_cast<std::size_t>(GetWindowTextW(edit, text.data(), static_cast<int>(text.size()))));
    return text;
}
}  // namespace
void ReportWindow::show(HWND owner, HINSTANCE instance, const std::wstring& text, const DialogStyle& dialog,
                        void (*place)(HWND, DWORD, DWORD)) {
    style = dialog;
    hint = translate("reportHint");
    if (!hwnd) {
        const DWORD flags = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, ex = WS_EX_DLGMODALFRAME;
        hwnd = CreateWindowExW(ex, L"BurnDotReport", translate("reportProblem").c_str(), flags, 0, 0, 100, 100,
                               owner, nullptr, instance, this);
        if (!hwnd) return;
        themed_caption(hwnd);
        set_app_icons(hwnd);
        place(hwnd, flags, ex);
        // Read-only: what is shown is exactly what Copy and Save put out. Still selectable, for copying a part.
        edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL |
                                   WS_VSCROLL,
                               0, 0, 1, 1, hwnd, reinterpret_cast<HMENU>(1), instance, nullptr);
        SendMessageW(edit, EM_SETLIMITTEXT, 1024 * 1024, 0);
        font = make_font(hwnd);
        SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        ActionStrip::create(hwnd, style, Copy,
                            {translate("copy"), translate("saveReport"), translate("openGitHub"), translate("close")});
        layout(hwnd, edit);
    }
    accessible_property(edit, (translate("reportProblem") + L". " + hint).c_str());
    SetWindowTextW(edit, text.c_str());
    InvalidateRect(hwnd, nullptr, TRUE);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(edit);
}
void ReportWindow::relabel() {
    if (!hwnd) return;
    hint = translate("reportHint");
    SetWindowTextW(hwnd, translate("reportProblem").c_str());
    accessible_property(edit, (translate("reportProblem") + L". " + hint).c_str());
    if (HWND strip = GetDlgItem(hwnd, ActionStrip::control_id)) {
        ActionStrip::caption(strip, Copy, translate("copy"));
        ActionStrip::caption(strip, Save, translate("saveReport"));
        ActionStrip::caption(strip, OpenGitHub, translate("openGitHub"));
        ActionStrip::caption(strip, Close, translate("close"));
    }
    InvalidateRect(hwnd, nullptr, TRUE);
}
LRESULT CALLBACK ReportWindow::proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* self = reinterpret_cast<ReportWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self) switch (msg) {
            case WM_CTLCOLOREDIT:
            case WM_CTLCOLORSTATIC:  // a read-only edit asks with this one
                return themed_field(wp);
            case WM_ERASEBKGND: {
                // The surface, and the line saying what the report holds and that nothing is sent.
                const auto& hint = self->hint;
                const bool drawn = draw_dialog(window, reinterpret_cast<HDC>(wp), self->style,
                                               [&](Canvas& c, IDWriteTextFormat* format, D2D1_RECT_F all) {
                                                   const auto box = D2D1::RectF(kPad, kPad, all.right - kPad,
                                                                                kPad + kHintHeight - 4);
                                                   c.aligned(hint, format, box, Role::InkMuted,
                                                             DWRITE_TEXT_ALIGNMENT_LEADING);
                                               });
                return drawn ? 1 : erase_dialog(window, wp);
            }
            case WM_DPICHANGED: {
                suggested_rect(window, lp);
                set_app_icons(window);
                if (self->font) DeleteObject(self->font);
                self->font = make_font(window);
                if (self->edit) {
                    SendMessageW(self->edit, WM_SETFONT, reinterpret_cast<WPARAM>(self->font), TRUE);
                    layout(window, self->edit);
                }
                return 0;
            }
            case WM_SIZE:
                if (self->edit) layout(window, self->edit);
                InvalidateRect(window, nullptr, TRUE);
                return 0;
            case WM_COMMAND:
                if (HIWORD(wp) != BN_CLICKED) break;
                if (LOWORD(wp) == Close || (LOWORD(wp) == IDCANCEL && !lp))
                    ShowWindow(window, SW_HIDE);
                else if (LOWORD(wp) >= Copy && LOWORD(wp) <= OpenGitHub && self->action)
                    self->action(window, text_of(self->edit), LOWORD(wp));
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
