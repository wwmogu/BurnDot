#include "panel_window.hpp"
#include "access.hpp"
#include "dpi.hpp"
#include <windowsx.h>

namespace ui {
namespace {
using burndot::DipRect;
D2D1_RECT_F screen(DipRect r) {
    const auto f = [](int n) { return static_cast<float>(n + theme::shadow); };
    return {f(r.x), f(r.y), f(r.right()), f(r.bottom())};
}
}  // namespace
void PanelWindow::layout(const burndot::PanelLayout& l) {
    layout_ = l;
    widgets.clear();
    focus_order.clear();
    scroll_rows.clear();
    scroll->measure(l.row_viewport, l.row_content_height);
    using Hit = burndot::PanelHit;
    pills.order.clear();
    rows.order = l.row_order;
    // Scrolling rows are not focus boxes of the layout: they follow the cost-mode control, in
    // display order, clipped to the viewport, and then the scroll bar.
    const auto add_scroll_rows = [&] {
        for (const int id : l.row_order) {
            const DipRect content = id == static_cast<int>(Hit::Inactive)
                                        ? l.inactive
                                        : l.rows[static_cast<std::size_t>(id - static_cast<int>(Hit::RowBase))];
            scroll_rows.push_back({id, content});
            focus_order.push_back(id);
            const auto r = scroll->clip(content);
            if (r.h > 0) widgets.push_back(std::make_shared<Button>(id, r));
        }
        if (scroll->maximum()) {
            widgets.push_back(scroll);
            focus_order.push_back(scroll_action);
        }
    };
    // The layout lists its focus boxes top to bottom, which is the keyboard order.
    for (const auto& [id, r] : l.focus) {
        focus_order.push_back(id);
        switch (static_cast<Hit>(id)) {
            case Hit::RangeToday:
            case Hit::RangeWeek:
            case Hit::RangeMonth:
            case Hit::RangeMore:
                pills.order.push_back(id);
                break;
            default:
                break;
        }
        widgets.push_back(std::make_shared<Button>(id, r));
        // The scrolling rows come right after the period tabs, the last focus box above them.
        if (l.scroll_rows && id == static_cast<int>(Hit::RangeMore)) add_scroll_rows();
    }
    for (const auto& b : l.bars) widgets.push_back(std::make_shared<Button>(b.id, b.rect));
}
int PanelWindow::hit(float x, float y) const { return hit_widget(x - theme::shadow, y - theme::shadow); }
burndot::DipRect PanelWindow::drag_handle() const {
    DipRect handle = layout_.header;
    for (const auto& box : layout_.focus) {
        if (box.rect.y < handle.bottom() && box.rect.bottom() > handle.y && box.rect.x > handle.x)
            handle.w = std::min(handle.w, box.rect.x - handle.x);
    }
    return handle;
}
void PanelWindow::end_header_drag() {
    const bool dragged = header_drag_;
    header_down_ = header_drag_ = false;
    if (dragged && drag_end) drag_end();
}
void PanelWindow::tab(bool backwards) {
    focus_next(backwards);
    reveal_focus();
}
void PanelWindow::reveal_focus() {
    for (const auto& row : scroll_rows) {
        if (row.id == input.focus) scroll->ensure_visible(row.rect.y, row.rect.h);
    }
}

LRESULT CALLBACK PanelWindow::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<PanelWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<PanelWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    auto& state = self->input;
    const UINT dpi = window_dpi(hwnd);
    const float x = dips(GET_X_LPARAM(lp), dpi) - theme::shadow;
    const float y = dips(GET_Y_LPARAM(lp), dpi) - theme::shadow;
    const auto activate = [&](int id) {
        if (id == scroll_action) {
            self->scroll->page();
            self->repaint();
        } else if (id)
            self->activate(hwnd, id);
    };
    switch (msg) {
        case WM_MOUSEMOVE: {
            if (self->header_down_) {
                POINT now{};
                GetCursorPos(&now);
                const int dx = now.x - self->header_origin_.x, dy = now.y - self->header_origin_.y;
                if (!self->header_drag_ && past_drag_threshold(hwnd, dx, dy)) {
                    self->header_drag_ = true;
                    if (self->drag_begin) self->drag_begin();
                }
                if (self->header_drag_ && self->drag_move) self->drag_move(dx, dy);
                return 0;
            }
            const int id = self->hit_widget(x, y);
            if (id != state.hover) {
                state.hover = id;
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&track);
                self->repaint();
            }
            return 0;
        }
        case WM_SETCURSOR: {
            // The move cursor over the header's drag handle says it can be dragged.
            POINT p{};
            GetCursorPos(&p);
            ScreenToClient(hwnd, &p);
            const float cx = dips(p.x, dpi) - theme::shadow;
            const float cy = dips(p.y, dpi) - theme::shadow;
            const DipRect handle = self->drag_handle();
            if (LOWORD(lp) == HTCLIENT && self->hit_widget(cx, cy) == 0 && cx >= handle.x && cy >= handle.y &&
                cx < handle.right() && cy < handle.bottom()) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                return TRUE;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        case WM_MOUSELEAVE:
            state.hover = 0;
            self->repaint();
            return 0;
        case WM_LBUTTONDOWN: {
            const DipRect handle = self->drag_handle();
            if (self->hit_widget(x, y) == 0 && x >= handle.x && y >= handle.y && x < handle.right() &&
                y < handle.bottom()) {
                self->header_down_ = true;
                self->header_drag_ = false;
                GetCursorPos(&self->header_origin_);
                SetFocus(hwnd);
                SetCapture(hwnd);
                return 0;
            }
            self->pointer_down(x, y);
            SetFocus(hwnd);
            SetCapture(hwnd);
            self->repaint();
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (self->header_down_) self->end_header_drag();
            state.press = 0;
            self->repaint();
            return 0;
        case WM_LBUTTONUP: {
            if (self->header_down_) {
                // Clear the press before ReleaseCapture, whose WM_CAPTURECHANGED would end it again.
                const bool dragged = self->header_drag_;
                self->header_down_ = self->header_drag_ = false;
                ReleaseCapture();
                if (dragged && self->drag_end) self->drag_end();
                return 0;
            }
            const int id = self->pointer_up(x, y);
            ReleaseCapture();
            activate(id);
            return 0;
        }
        case WM_MOUSEWHEEL:
            self->scroll->wheel(GET_WHEEL_DELTA_WPARAM(wp), 4);
            self->repaint();
            return 0;
        // The card does not close when it loses activation: clicking elsewhere, Alt+Tab, pressing or
        // dragging the ball, Settings and menus all leave it open. It closes on a ball click, Esc, its
        // close button and the tray.
        case WM_ACTIVATE:
            return 0;
        case WM_KEYDOWN:
            if (wp == 'C' && (GetKeyState(VK_CONTROL) & 0x8000) && self->copy_text) {
                self->copy_text();
                return 0;
            }
            if (wp == VK_ESCAPE)
                self->activate(hwnd, 4);
            else if (wp == VK_F5)
                self->activate(hwnd, 2);
            else if (wp >= '1' && wp <= '3')
                self->activate(hwnd, 10 + static_cast<int>(wp - '1'));
            else if (wp == VK_TAB) {
                self->tab(GetKeyState(VK_SHIFT) < 0);
                self->repaint();
            } else if (wp == VK_SPACE || wp == VK_RETURN)
                activate(self->focused_action());
            else if (state.focus == scroll_action && (wp == VK_DOWN || wp == VK_UP)) {
                self->scroll->scroll_by(wp == VK_DOWN ? 36 : -36);
                self->repaint();
            } else if (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP || wp == VK_DOWN) {
                const bool previous = wp == VK_LEFT || wp == VK_UP;
                if (self->pills.navigate(state, previous) || self->rows.navigate(state, previous)) {
                    self->reveal_focus();
                    self->repaint();
                }
            }
            return 0;
        case WM_DPICHANGED:
            suggested_rect(hwnd, lp);
            if (self->dpi_changed) self->dpi_changed();
            self->repaint();
            return 0;
        case WM_GETOBJECT: {
            LRESULT result = 0;
            if (access_wm_getobject(hwnd, wp, lp, result)) return result;
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

void PanelWindow::publish_access(HWND hwnd, std::wstring name, const std::function<AccessItem(int)>& describe) const {
    std::vector<AccessItem> items;
    for (const auto& widget : widgets) {
        AccessItem item = describe(widget->id);
        if (item.name.empty()) continue;
        if (item.role == 0) item.role = ROLE_SYSTEM_PUSHBUTTON;
        item.x = widget->rect.x + theme::shadow;
        item.y = widget->rect.y + theme::shadow;
        item.w = widget->rect.w;
        item.h = widget->rect.h;
        items.push_back(std::move(item));
    }
    // The drag handle comes last: hit testing takes the first item under the point, and it never
    // overlaps a control anyway.
    AccessItem handle = describe(static_cast<int>(burndot::PanelHit::Header));
    if (!handle.name.empty()) {
        const DipRect r = drag_handle();
        if (handle.role == 0) handle.role = ROLE_SYSTEM_GROUPING;
        handle.x = r.x + theme::shadow;
        handle.y = r.y + theme::shadow;
        handle.w = r.w;
        handle.h = r.h;
        items.push_back(std::move(handle));
    }
    access_publish(hwnd, std::move(name), ROLE_SYSTEM_PANE, std::move(items));
}

void PanelWindow::controls(ID2D1RenderTarget* rt) const {
    Canvas canvas(rt);
    const Labels none{};
    for (const auto& w : widgets) w->paint(canvas, screen(w->rect), nullptr, none, false);
}
void PanelWindow::overlay(ID2D1RenderTarget* rt) const {
    Canvas canvas(rt);
    for (const auto& w : widgets) {
        // The layout places each ring so that it stays clear of its neighbours' rings and of what the
        // control shows (burndot::control_ring). The row scroll bar, 2 DIPs right of the rows, keeps
        // its ring 1 DIP inside its own slot; the pixel style's thicker ring takes the whole slot, so that
        // it stays clear of the bar it surrounds.
        auto ring = burndot::control_ring(layout_, w->id, w->rect);
        if (w == scroll && !pixel::active()) {
            ring.x += 1;
            ring.w -= 2;
        }
        w->overlay(canvas, screen(ring), input, true);
    }
}
}  // namespace ui
