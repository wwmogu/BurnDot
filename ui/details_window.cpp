// The Details window itself: creating and placing it, and routing the mouse and the keyboard to its kit
// page. What it shows is details_view.cpp.
#include "details_window.hpp"
#include "details_layout.hpp"
#include "native_properties.hpp"
#include "burndot/geometry.hpp"

#include <windowsx.h>

namespace ui {
using namespace details_detail;

// ---- The window ----

void DetailsWindow::refresh() {
    if (!hwnd) return;
    SetWindowTextW(hwnd, label("details").c_str());
    hover_day = -1;
    build();
    repaint();
}

void DetailsWindow::repaint(bool focus_changed, int changed_id) {
    if (!hwnd) return;
    InvalidateRect(hwnd, nullptr, FALSE);
    kit::publish(hwnd, label("details"), page, focus_changed, changed_id);
}

void DetailsWindow::handle(const kit::Event& event) {
    switch (event.type) {
        case kit::EventType::None:
        case kit::EventType::OpenMenu:
            return;
        case kit::EventType::Redraw:
            repaint();
            return;
        case kit::EventType::Changed:
            if (event.id == kRange) range = event.value;
            if (event.id == kMetric) tokens = event.value == 1;
            hover_day = -1;
            build();
            repaint(false, event.id);
            return;
        case kit::EventType::Activated:
            if (event.id == kClose) DestroyWindow(hwnd);
            return;
    }
}

void DetailsWindow::show(HWND owner, RECT anchor, HMONITOR monitor, const DialogStyle& dialog,
                         const burndot::Settings& data, const burndot::Analysis& usage, const burndot::ScanStats& stats,
                         Host callbacks) {
    if (hwnd) {
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        return;
    }
    host = callbacks;
    style = dialog;
    settings = &data;
    analysis = &usage;
    scan = &stats;
    hover_day = -1;
    page = {};
    // Owned by the ball, like Settings: above the ball, and above other windows only while the ball is.
    constexpr DWORD flags = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    constexpr DWORD ex = WS_EX_CONTROLPARENT;
    const UINT dpi = dpi_for_monitor(monitor);
    RECT frame{0, 0, pixels(kWidth, dpi), pixels(kHeight, dpi)};
    adjust_frame(frame, flags, ex, dpi);
    const int w = frame.right - frame.left, h = frame.bottom - frame.top;
    const auto work = work_of(monitor);
    burndot::Placement placed;
    if (moved_to) {
        placed = burndot::clamp_outer(work, moved_to->x, moved_to->y, w, h);
    } else {
        const burndot::PxRect around{anchor.left, anchor.top, anchor.right - anchor.left, anchor.bottom - anchor.top};
        placed = burndot::place_beside(work, around, w, h, pixels(kGap, dpi));
    }
    const auto& r = placed.outer;
    auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(owner, GWLP_HINSTANCE));
    hwnd = CreateWindowExW(ex, L"BurnDotDetails", label("details").c_str(), flags, r.x, r.y, r.w, r.h, owner, nullptr,
                           instance, this);
    if (!hwnd) return;
    themed_caption(hwnd);
    set_app_icons(hwnd);
    build();
    page.set_focus(kRange);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    repaint(true);
}

void DetailsWindow::key(WPARAM vk) {
    using burndot::KitKey;
    if (vk == VK_ESCAPE) {
        DestroyWindow(hwnd);
        return;
    }
    if (vk == VK_TAB) {
        page.tab(GetKeyState(VK_SHIFT) < 0);
        repaint(true);
        return;
    }
    KitKey k;
    switch (vk) {
        case VK_LEFT:
            k = KitKey::Left;
            break;
        case VK_RIGHT:
            k = KitKey::Right;
            break;
        case VK_UP:
            k = KitKey::Up;
            break;
        case VK_DOWN:
            k = KitKey::Down;
            break;
        case VK_HOME:
            k = KitKey::Home;
            break;
        case VK_END:
            k = KitKey::End;
            break;
        case VK_PRIOR:
            // Nothing here pages through values, so Page Up and Page Down scroll the analysis.
            page.scroll.scroll_by(-page.viewport.h + 40);
            repaint();
            return;
        case VK_NEXT:
            page.scroll.scroll_by(page.viewport.h - 40);
            repaint();
            return;
        case VK_SPACE:
            k = KitKey::Space;
            break;
        case VK_RETURN:
            k = KitKey::Enter;
            break;
        default:
            return;
    }
    const int before = page.focus();
    handle(page.key(k));
    if (hwnd && page.focus() != before) repaint(true);
}

LRESULT CALLBACK DetailsWindow::proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* self = reinterpret_cast<DetailsWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->hwnd) return DefWindowProcW(window, msg, wp, lp);
    const UINT dpi = window_dpi(window);
    const float x = dips(GET_X_LPARAM(lp), dpi), y = dips(GET_Y_LPARAM(lp), dpi);
    auto& page = self->page;
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(window, &ps);
            draw_dialog(window, dc, self->style, [&](Canvas& c, IDWriteTextFormat*, D2D1_RECT_F) {
                self->paint(*c.target(), self->host.fonts(), &self->pixel_text);
            });
            EndPaint(window, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
            const bool moved = self->hover_at(x, y);
            self->handle(page.pointer_move(x, y));
            if (moved) InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSELEAVE:
            self->hover_day = -1;
            self->handle(page.pointer_leave());
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            SetFocus(window);
            const int before = page.focus();
            self->handle(page.pointer_down(x, y));
            if (page.pressed()) SetCapture(window);
            if (page.focus() != before) self->repaint(true);
            return 0;
        }
        case WM_LBUTTONUP: {
            const bool captured = GetCapture() == window;
            const auto event = page.pointer_up(x, y);
            if (captured) ReleaseCapture();
            self->handle(event);
            return 0;
        }
        case WM_CAPTURECHANGED:
            page.cancel_press();
            self->repaint();
            return 0;
        case WM_MOUSEWHEEL: {
            self->handle(page.wheel(GET_WHEEL_DELTA_WPARAM(wp)));
            // The wheel's position is in screen coordinates; the bar under the mouse moves with the page.
            POINT at{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(window, &at);
            if (self->hover_at(dips(at.x, dpi), dips(at.y, dpi))) InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
        case WM_KEYDOWN:
            self->key(wp);
            return 0;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            self->repaint(msg == WM_SETFOCUS);
            return 0;
        case WM_GETOBJECT: {
            LRESULT result = 0;
            if (access_wm_getobject(window, wp, lp, result)) return result;
            break;
        }
        case WM_EXITSIZEMOVE: {
            RECT r{};
            if (GetWindowRect(window, &r)) self->moved_to = POINT{r.left, r.top};
            return 0;
        }
        case WM_DPICHANGED:
            suggested_rect(window, lp);
            set_app_icons(window);
            self->repaint();
            return 0;
        case WM_CLOSE:
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            self->hwnd = nullptr;
            self->pixel_text.release();
            if (self->host.closed) self->host.closed();
            return 0;
    }
    return DefWindowProcW(window, msg, wp, lp);
}
}  // namespace ui
