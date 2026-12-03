#include "dialog_paint.hpp"

namespace ui {
namespace {
LRESULT CALLBACK control_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR is_button, DWORD_PTR data) {
    const auto& style = *reinterpret_cast<const DialogStyle*>(data);
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        const bool ok = draw_dialog(hwnd, dc, style, [&](Canvas& c, IDWriteTextFormat* font, D2D1_RECT_F r) {
            std::wstring label(static_cast<size_t>(GetWindowTextLengthW(hwnd)) + 1, L'\0');
            label.resize(static_cast<size_t>(GetWindowTextW(hwnd, label.data(), static_cast<int>(label.size()))));
            if (!is_button) {
                c.text(label, font, r, Role::Ink);
                return;
            }
            const auto state = SendMessageW(hwnd, BM_GETSTATE, 0, 0);
            const auto type = GetWindowLongPtrW(hwnd, GWL_STYLE) & BS_TYPEMASK;
            if (type == BS_AUTOCHECKBOX) label.insert(0, (state & BST_CHECKED) ? L"\u2611  " : L"\u2610  ");
            r.left += 2;
            r.right -= 2;
            r.top += 2;
            r.bottom -= 2;
            Button button(1, {}, label);
            button.paint(c, r, font, {}, (state & BST_PUSHED) != 0);
            Interaction input;
            input.focus = GetFocus() == hwnd;
            POINT cursor{};
            GetCursorPos(&cursor);
            input.hover = WindowFromPoint(cursor) == hwnd;
            button.overlay(c, r, input);
        });
        if (!ok) DefSubclassProc(hwnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_MOUSEMOVE) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
    }
    const auto result = DefSubclassProc(hwnd, msg, wp, lp);
    switch (msg) {
        case WM_MOUSEMOVE:
        case WM_MOUSELEAVE:
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case BM_SETSTATE:
        case BM_SETCHECK:
        case WM_SETTEXT:
            InvalidateRect(hwnd, nullptr, FALSE);
            break;
    }
    return result;
}
}  // namespace
void style_control(HWND hwnd, const DialogStyle& style, bool button) {
    SetWindowSubclass(hwnd, control_proc, button ? 1 : 0, reinterpret_cast<DWORD_PTR>(&style));
}
LRESULT erase_dialog(HWND window, WPARAM dc) {
    const auto color = theme::color(Role::Surface);
    SetDCBrushColor(reinterpret_cast<HDC>(dc), RGB((color >> 16) & 255, (color >> 8) & 255, color & 255));
    RECT r{};
    GetClientRect(window, &r);
    FillRect(reinterpret_cast<HDC>(dc), &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    return 1;
}
}  // namespace ui
