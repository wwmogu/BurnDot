#include "action_strip.hpp"
#include "widget_container.hpp"
#include <windowsx.h>

namespace ui {
namespace {
constexpr wchar_t class_name[] = L"BurnDotActions";
struct Strip : WidgetContainer {
    HWND window{};
    const DialogStyle* style{};
    int first{};
    std::vector<std::wstring> labels;
    bool selected = false;
    void name() const {
        std::wstring text;
        for (size_t i = 0; i < labels.size(); ++i) {
            if (input.focus && input.focus != first + static_cast<int>(i)) continue;
            if (!text.empty()) text += L", ";
            text += labels[i];
        }
        SetWindowTextW(window, text.c_str());
    }
    void layout() {
        name();
        RECT client{};
        GetClientRect(window, &client);
        const UINT dpi = window_dpi(window);
        const int width = static_cast<int>(dips(client.right, dpi));
        const int height = static_cast<int>(dips(client.bottom, dpi));
        const int count = static_cast<int>(labels.size());
        widgets.clear();
        focus_order.clear();
        for (int i = 0; i < count; ++i) {
            const int left = width * i / count;
            const int right = width * (i + 1) / count;
            burndot::DipRect box{left + 3, 3, std::max(0, right - left - 6), std::max(0, height - 6)};
            widgets.push_back(std::make_shared<Button>(first + i, box, labels[i]));
            focus_order.push_back(first + i);
        }
        InvalidateRect(window, nullptr, FALSE);
    }
    void paint() const {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(window, &ps);
        draw_dialog(window, dc, *style, [&](Canvas& canvas, IDWriteTextFormat* font, D2D1_RECT_F) {
            for (const auto& button : widgets) {
                const auto r = button->bounds();
                button->paint(canvas, r, font, {}, selected);
                button->overlay(canvas, r, input);
            }
        });
        EndPaint(window, &ps);
    }
    bool internal_tab(bool previous) const {
        return !focus_order.empty() && input.focus != (previous ? focus_order.front() : focus_order.back());
    }
    void notify(int id, int code = BN_CLICKED) const {
        if (id) SendMessageW(GetParent(window), WM_COMMAND, MAKEWPARAM(id, code), reinterpret_cast<LPARAM>(window));
    }
};
Strip* state(HWND hwnd) { return reinterpret_cast<Strip*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)); }
LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* initial = static_cast<Strip*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        auto* s = new Strip(std::move(*initial));
        s->window = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
    }
    auto* s = state(hwnd);
    if (!s) return DefWindowProcW(hwnd, msg, wp, lp);
    const bool previous = GetKeyState(VK_SHIFT) < 0;
    const UINT dpi = window_dpi(hwnd);
    const auto x = dips(GET_X_LPARAM(lp), dpi), y = dips(GET_Y_LPARAM(lp), dpi);
    switch (msg) {
        case WM_SIZE:
            s->layout();
            return 0;
        case WM_PAINT:
            s->paint();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_GETDLGCODE:
            if (lp &&
                (wp == VK_RETURN || wp == VK_SPACE || wp == VK_ESCAPE || (wp == VK_TAB && s->internal_tab(previous))))
                return DLGC_WANTMESSAGE;
            return 0;
        case WM_SETFOCUS:
            s->input.focus = 0;
            s->focus_next(previous);
            s->notify(s->focused_action(), BN_SETFOCUS);
            break;
        case WM_KILLFOCUS:
            s->input.focus = s->input.press = 0;
            break;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&track);
            s->input.hover = s->hit_widget(x, y);
            break;
        }
        case WM_MOUSELEAVE:
            s->input.hover = 0;
            break;
        case WM_LBUTTONDOWN:
            SetFocus(hwnd);
            s->pointer_down(x, y);
            SetCapture(hwnd);
            break;
        case WM_CAPTURECHANGED:
            s->input.press = 0;
            break;
        case WM_LBUTTONUP: {
            int id = s->pointer_up(x, y);
            ReleaseCapture();
            s->notify(id);
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_TAB)
                s->focus_next(previous);
            else if (wp == VK_SPACE || wp == VK_RETURN)
                s->notify(s->focused_action());
            else if (wp == VK_ESCAPE)
                SendMessageW(GetAncestor(hwnd, GA_ROOT), WM_CLOSE, 0, 0);
            break;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            delete s;
            return DefWindowProcW(hwnd, msg, wp, lp);
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (msg == WM_KEYDOWN || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_LBUTTONDOWN) s->name();
    InvalidateRect(hwnd, nullptr, FALSE);
    return 0;
}
}  // namespace
HWND ActionStrip::create(HWND parent, const DialogStyle& style, int first, std::vector<std::wstring> labels) {
    auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(parent, GWLP_HINSTANCE));
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpszClassName = class_name;
    wc.lpfnWndProc = proc;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    Strip initial;
    initial.style = &style;
    initial.first = first;
    initial.labels = std::move(labels);
    return CreateWindowW(class_name, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 1, 1, parent,
                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(control_id)), instance, &initial);
}
void ActionStrip::caption(HWND strip, int action, std::wstring text) {
    auto* s = state(strip);
    if (!s || action < s->first || action - s->first >= static_cast<int>(s->labels.size())) return;
    s->labels[action - s->first] = std::move(text);
    s->layout();
}
void ActionStrip::select(HWND strip, bool selected) {
    if (auto* s = state(strip)) {
        s->selected = selected;
        InvalidateRect(strip, nullptr, FALSE);
    }
}
}  // namespace ui
