#include "details_window.hpp"
#include "access.hpp"
#include "native_properties.hpp"
#include "dpi.hpp"
#include "theme.hpp"
#include "utf.hpp"
#include "action_strip.hpp"
#include "burndot/i18n.hpp"
#include <windowsx.h>

namespace ui {
namespace {
constexpr int row_height = 84;
constexpr int raw_height = 164;
constexpr wchar_t body_class[] = L"BurnDotSections";

Role status_ink(Health health) {
    switch (health) {
        case Health::Ok:
            return Role::Success;
        case Health::Partial:
            return Role::Warning;
        case Health::Failed:
            return Role::Error;
        default:
            return Role::InkMuted;
    }
}

struct Body {
    HWND hwnd{}, toggle{}, edit{};
    const DialogStyle* style{};
    HFONT font{};
    UINT dpi = 0;
    bool expanded = false;
    DetailSections rows;
    std::wstring notice;
    std::string language;
    ScrollArea scroll{5};
    Interaction track_input;

    ~Body() {
        if (font) DeleteObject(font);
    }
    void toggle_caption() {
        ActionStrip::caption(toggle, 1, widen(ui_string(language, expanded ? "hideDiagnostics" : "rawDiagnostics")));
    }
    int px(int n) const { return pixels(n, dpi); }
    int rows_top() const { return notice.empty() ? 34 : 66; }
    int toggle_y() const { return rows_top() + static_cast<int>(rows.size()) * row_height; }
    void fonts() {
        auto make = [&](int weight) {
            return CreateFontW(-px(13), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, theme::family(language == "zh"));
        };
        HFONT old = font;
        font = make(FW_NORMAL);
        for (HWND child : {edit, toggle}) SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        if (old) DeleteObject(old);
    }
    void layout(int delta = 0) {
        if (!toggle) return;
        const UINT current = window_dpi(hwnd);
        if (dpi != current) {
            dpi = current;
            fonts();
        }
        RECT r{};
        GetClientRect(hwnd, &r);
        const int view = static_cast<int>(dips(r.bottom, dpi));
        const int content = toggle_y() + 40 + (expanded ? raw_height + 4 : 0);
        const int width = static_cast<int>(dips(r.right, dpi));
        scroll.measure({0, 0, std::max(0, width - 14), view}, content);
        scroll.scroll_by(delta);
        const int y = px(toggle_y() - scroll.offset());
        MoveWindow(toggle, px(10), y, px(200), px(30), TRUE);
        MoveWindow(edit, px(10), y + px(34), std::max(1, static_cast<int>(r.right) - px(34)), px(raw_height), TRUE);
        ShowWindow(edit, expanded ? SW_SHOW : SW_HIDE);
        InvalidateRect(hwnd, nullptr, FALSE);
        publish_access();
    }
    void publish_access() const {
        std::vector<AccessItem> items;
        RECT client{};
        GetClientRect(hwnd, &client);
        const int width = std::max(1, static_cast<int>(dips(client.right, dpi ? dpi : 96)));
        int top = rows_top();
        for (const auto& row : rows) {
            AccessItem item;
            item.name = widen(row.title + " " + row.status + " " + row.tokens);
            item.role = ROLE_SYSTEM_STATICTEXT;
            item.x = 0;
            item.y = top - scroll.offset();
            item.w = width;
            item.h = row_height;
            items.push_back(std::move(item));
            top += row_height;
        }
        AccessItem toggle_item;
        toggle_item.name = widen(ui_string(language, expanded ? "hideDiagnostics" : "rawDiagnostics"));
        toggle_item.role = ROLE_SYSTEM_PUSHBUTTON;
        toggle_item.x = 10;
        toggle_item.y = toggle_y() - scroll.offset();
        toggle_item.w = 200;
        toggle_item.h = 30;
        items.push_back(std::move(toggle_item));
        const std::wstring name = notice.empty() ? widen(burndot::tr(language, "details")) : notice;
        access_publish(hwnd, name, ROLE_SYSTEM_LIST, std::move(items));
    }
    void paint() const {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        draw_dialog(hwnd, dc, *style, [&](Canvas& canvas, IDWriteTextFormat* face, D2D1_RECT_F bounds) {
            const float width = bounds.right - 14;
            const float start = -static_cast<float>(scroll.offset());
            canvas.text(widen(burndot::tr(language, "details")), face, {12, start + 6, width - 12, start + 30},
                        Role::Ink);
            canvas.text(notice, face, {12, start + 30, width - 12, start + 62}, Role::Accent);
            int top = rows_top();
            for (const auto& row : rows) {
                const auto visible = scroll.clip({0, top, static_cast<int>(width), row_height});
                const float y = start + static_cast<float>(top);
                top += row_height;
                if (!visible.h) continue;
                canvas.text(widen(row.title), face, {12, y, width - 100, y + 24}, Role::Ink);
                const Chip chip({static_cast<int>(width) - 94, static_cast<int>(y), 82, 22}, widen(row.status),
                                status_ink(row.health));
                chip.paint(canvas, chip.bounds(), face, {}, false);
                const float cols[] = {12, width * .16f, width * .32f, width * .58f, width - 12};
                const char* keys[] = {"filesLabel", "rowsLabel", "tokens", "latestLabel"};
                const std::string* values[] = {&row.files, &row.rows, &row.tokens, &row.latest};
                for (int i = 0; i < 4; ++i) {
                    canvas.text(widen(burndot::tr(language, keys[i])), face, {cols[i], y + 25, cols[i + 1] - 4, y + 45},
                                Role::InkMuted);
                    canvas.text(widen(*values[i]), face, {cols[i], y + 45, cols[i + 1] - 4, y + 70}, Role::Ink);
                }
                canvas.round({12, y + 76, width - 12, y + 77}, 0, Role::Border);
            }
            if (scroll.maximum()) {
                scroll.paint(canvas, scroll.bounds(), face, {}, false);
                scroll.overlay(canvas, scroll.bounds(), track_input);
            }
        });
        EndPaint(hwnd, &ps);
    }
};

Body* body(HWND view) { return reinterpret_cast<Body*>(GetWindowLongPtrW(view, GWLP_USERDATA)); }
LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Body* b = body(hwnd);
    if (msg == WM_CREATE) {
        b = new Body;
        b->hwnd = hwnd;
        b->style = static_cast<const DialogStyle*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(b));
        b->toggle = ActionStrip::create(hwnd, *b->style, 1, {L""});
        b->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                  WS_CHILD | WS_TABSTOP | WS_VSCROLL | ES_READONLY | ES_MULTILINE, 0, 0, 1, 1, hwnd,
                                  nullptr, nullptr, nullptr);
        b->layout();
        return 0;
    }
    if (b) switch (msg) {
            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLOREDIT:
                if (reinterpret_cast<HWND>(lp) == b->edit) return themed_field(wp);
                break;
            case WM_GETOBJECT: {
                LRESULT result = 0;
                if (access_wm_getobject(hwnd, wp, lp, result)) return result;
                break;
            }
            case WM_PAINT:
                b->paint();
                return 0;
            case WM_SIZE:
            case WM_DPICHANGED_AFTERPARENT:
                b->layout();
                return 0;
            case WM_MOUSEWHEEL:
                b->scroll.wheel(GET_WHEEL_DELTA_WPARAM(wp), 3);
                b->layout();
                return 0;
            case WM_MOUSEMOVE:
            case WM_LBUTTONDOWN: {
                const float x = dips(GET_X_LPARAM(lp), b->dpi);
                const float y = dips(GET_Y_LPARAM(lp), b->dpi);
                const int hit = b->scroll.hit(x, y) ? b->scroll.id : 0;
                if (msg == WM_LBUTTONDOWN && hit) {
                    SetFocus(hwnd);
                    SetCapture(hwnd);
                    b->track_input.down(hit);
                }
                if (hit && !b->track_input.hover) {
                    TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
                    TrackMouseEvent(&track);
                }
                b->track_input.hover = hit;
                if (b->track_input.press) {
                    b->scroll.seek(y);
                    b->layout();
                } else
                    InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            case WM_LBUTTONUP:
                if (GetCapture() == hwnd) ReleaseCapture();
                return 0;
            case WM_MOUSELEAVE:
                b->track_input.hover = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_CAPTURECHANGED:
                b->track_input.press = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_KILLFOCUS:
                b->track_input.focus = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_GETDLGCODE:
                return DLGC_WANTARROWS;
            case WM_KEYDOWN:
                if (wp == VK_UP || wp == VK_DOWN)
                    b->layout(wp == VK_UP ? -20 : 20);
                else if (wp == VK_PRIOR || wp == VK_NEXT)
                    b->layout(wp == VK_PRIOR ? -b->scroll.rect.h : b->scroll.rect.h);
                return 0;
            case WM_COMMAND:
                if (LOWORD(wp) == 1 && HIWORD(wp) == BN_SETFOCUS) {
                    b->scroll.ensure_visible(b->toggle_y(), 32);
                    b->layout();
                }
                if (LOWORD(wp) == 1 && HIWORD(wp) == BN_CLICKED) {
                    b->expanded = !b->expanded;
                    b->toggle_caption();
                    ActionStrip::select(b->toggle, b->expanded);
                    b->layout(b->expanded ? raw_height + 4 : 0);
                }
                return 0;
            case WM_NCDESTROY:
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                delete b;
                break;
        }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
}  // namespace

HWND DetailsWindow::create(HWND parent, HINSTANCE instance, const DialogStyle& style) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = body_class;
    RegisterClassW(&wc);
    return CreateWindowExW(WS_EX_CONTROLPARENT, body_class, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 1, 1,
                           parent, nullptr, instance, const_cast<DialogStyle*>(&style));
}
void DetailsWindow::update(HWND view, DetailSections sections, std::wstring raw, std::string language,
                           std::wstring notice) {
    Body* b = body(view);
    if (!b) return;
    b->rows = std::move(sections);
    b->notice = std::move(notice);
    if (b->language != language) {
        b->language = std::move(language);
        b->fonts();
        b->toggle_caption();
    }
    std::wstring description = b->notice;
    for (const auto& row : b->rows)
        description += L"\n" + widen(row.title + ": " + row.status + ", " + row.tokens + " " +
                                     burndot::tr(b->language, "tokens"));
    SetWindowTextW(view, description.c_str());
    SetWindowTextW(b->edit, raw.c_str());
    b->layout();
}
void DetailsWindow::collapse(HWND view) {
    Body* b = body(view);
    if (!b) return;
    b->expanded = false;
    b->toggle_caption();
    b->scroll.scroll_by(-b->scroll.offset());
    ActionStrip::select(b->toggle, false);
    b->layout();
}
}  // namespace ui
