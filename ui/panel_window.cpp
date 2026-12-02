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
    widgets.clear();
    focus_order.clear();
    scroll_rows.clear();
    scroll->measure(l.row_viewport, l.row_content_height);
    using Hit = burndot::PanelHit;
    pills.order.clear();
    modes.order.clear();
    rows.order.clear();
    for (size_t i = 0; i < l.rows.size(); ++i)
        rows.order.push_back(static_cast<int>(Hit::RowBase) + static_cast<int>(i));
    for (const auto& [id, r] : l.focus) {
        focus_order.push_back(id);
        std::wstring_view glyph;
        const int first_notice = static_cast<int>(Hit::NoticeBase);
        if (id == first_notice || id == first_notice + 1) {
            widgets.push_back(std::make_unique<Chip>(id, r, 7 + static_cast<size_t>(id - first_notice)));
            continue;
        }
        switch (static_cast<Hit>(id)) {
            case Hit::RangeToday:
            case Hit::RangeWeek:
            case Hit::RangeMonth:
            case Hit::RangeMore:
                widgets.push_back(std::make_unique<Pill>(id, r, pills.order.size()));
                pills.order.push_back(id);
                continue;
            case Hit::ModeAuto:
            case Hit::ModeTable:
            case Hit::ModeLogged:
                widgets.push_back(std::make_unique<SegmentedControl::Segment>(id, r, 4 + modes.order.size()));
                modes.order.push_back(id);
                continue;
            case Hit::Refresh:
                glyph = L"\u27F3";
                break;
            case Hit::Settings:
                glyph = L"\u2699";
                break;
            case Hit::Close:
                glyph = L"\u2715";
                break;
            default:
                break;
        }
        widgets.push_back(std::make_unique<Button>(id, r, glyph));
    }
    if (l.scroll_rows) {
        scroll_rows = l.rows;
        if (scroll->maximum()) {
            widgets.push_back(scroll);
            focus_order.push_back(scroll_action);
        }
        for (std::size_t i = 0; i < l.rows.size(); ++i) {
            focus_order.push_back(20 + static_cast<int>(i));
            auto r = scroll->clip(l.rows[i]);
            if (r.h > 0) widgets.push_back(std::make_unique<Button>(rows.order[i], r));
        }
    }
    std::sort(focus_order.begin(), focus_order.end(),
              [](int a, int b) { return (a == 30 ? 39 : a) < (b == 30 ? 39 : b); });
    for (const auto& b : l.bars) widgets.push_back(std::make_unique<Button>(b.id, b.rect));
}
int PanelWindow::hit(float x, float y) const { return hit_widget(x - theme::shadow, y - theme::shadow); }
void PanelWindow::tab(bool backwards) {
    focus_next(backwards);
    reveal_focus();
}
void PanelWindow::reveal_focus() {
    const int i = input.focus - 20;
    if (i < 0 || i >= static_cast<int>(scroll_rows.size())) return;
    const auto row = scroll_rows[static_cast<std::size_t>(i)];
    scroll->ensure_visible(row.y, row.h);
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
            const int id = self->hit_widget(x, y);
            if (id != state.hover) {
                state.hover = id;
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&track);
                self->repaint();
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            state.hover = 0;
            self->repaint();
            return 0;
        case WM_LBUTTONDOWN:
            self->pointer_down(x, y);
            SetFocus(hwnd);
            SetCapture(hwnd);
            self->repaint();
            return 0;
        case WM_CAPTURECHANGED:
            state.press = 0;
            self->repaint();
            return 0;
        case WM_LBUTTONUP: {
            const int id = self->pointer_up(x, y);
            ReleaseCapture();
            activate(id);
            return 0;
        }
        case WM_MOUSEWHEEL:
            self->scroll->wheel(GET_WHEEL_DELTA_WPARAM(wp), 4);
            self->repaint();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && self->keep_open && !self->keep_open()) self->activate(hwnd, 4);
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
                if (self->pills.navigate(state, previous) || self->modes.navigate(state, previous) ||
                    self->rows.navigate(state, previous)) {
                    self->reveal_focus();
                    self->repaint();
                }
            }
            return 0;
        case WM_DPICHANGED:
            suggested_rect(hwnd, lp);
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

void PanelWindow::publish_access(HWND hwnd, std::wstring name, const std::function<std::wstring(int)>& name_of) const {
    std::vector<AccessItem> items;
    for (const auto& widget : widgets) {
        AccessItem item;
        item.name = name_of(widget->id);
        if (item.name.empty()) continue;
        item.role = ROLE_SYSTEM_PUSHBUTTON;
        item.x = widget->rect.x + theme::shadow;
        item.y = widget->rect.y + theme::shadow;
        item.w = widget->rect.w;
        item.h = widget->rect.h;
        items.push_back(std::move(item));
    }
    access_publish(hwnd, std::move(name), ROLE_SYSTEM_PANE, std::move(items));
}

void PanelWindow::controls(ID2D1RenderTarget* rt, IDWriteTextFormat* font, const Labels& labels, int range,
                           int mode) const {
    Canvas canvas(rt);
    for (const auto& w : widgets) {
        w->paint(canvas, screen(w->rect), font, labels, w->id == range || w->id == mode);
    }
}
void PanelWindow::overlay(ID2D1RenderTarget* rt) const {
    Canvas canvas(rt);
    for (const auto& w : widgets) w->overlay(canvas, screen(w->rect), input);
}
}  // namespace ui
