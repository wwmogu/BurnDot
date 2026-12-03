#include "ball_window.hpp"
#include "theme.hpp"
#include "utf.hpp"
#include "view_text.hpp"
#include <algorithm>
#include <cmath>
#include <windowsx.h>
#include "burndot/geometry.hpp"

namespace ui {
namespace {
void progress_arc(ID2D1RenderTarget& rt, ID2D1Brush* brush, float radius, float degrees) {
    if (degrees <= 0.5f) return;
    ID2D1Factory* factory = nullptr;
    rt.GetFactory(&factory);
    ID2D1PathGeometry* path = nullptr;
    const HRESULT created = factory->CreatePathGeometry(&path);
    factory->Release();
    if (FAILED(created)) return;
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(path->Open(&sink))) {
        const float sweep = std::min(degrees, 359.0f);
        const float angle = -1.5707963f + sweep * 3.14159265f / 180.0f;
        sink->BeginFigure({32, 32 - radius}, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddArc(D2D1::ArcSegment({32 + radius * std::cos(angle), 32 + radius * std::sin(angle)}, {radius, radius},
                                      0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                      sweep > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (SUCCEEDED(sink->Close())) rt.DrawGeometry(path, brush, 2.5f);
        sink->Release();
    }
    path->Release();
}
}  // namespace

LRESULT CALLBACK BallWindow::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<BallWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<BallWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
        case WM_LBUTTONDOWN: {
            self->begin_drag(hwnd);
            self->down = true;
            self->dragging = false;
            self->hovering = true;
            GetCursorPos(&self->pointer_origin);
            RECT window{};
            GetWindowRect(hwnd, &window);
            self->window_origin = {window.left, window.top};
            SetCapture(hwnd);
            self->repaint();
            return 0;
        }
        case WM_MOUSEMOVE:
            if (!self->hovering) {
                self->hovering = true;
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&track);
                self->enter();
            }
            if (self->down) {
                POINT now{};
                GetCursorPos(&now);
                const int dx = now.x - self->pointer_origin.x, dy = now.y - self->pointer_origin.y;
                if (!self->dragging && burndot::pointer_is_drag(dx, dy, 4)) self->dragging = true;
                if (self->dragging) self->move(self->window_origin.x + dx, self->window_origin.y + dy);
            }
            return 0;
        case WM_MOUSELEAVE:
            self->hovering = false;
            if (!self->down) self->leave();
            return 0;
        case WM_LBUTTONUP:
            if (self->down) {
                const bool drag = self->dragging;
                self->down = self->dragging = false;
                ReleaseCapture();
                if (drag)
                    self->drop();
                else
                    self->click();
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (self->down) {
                self->down = self->dragging = false;
                self->drop();
            }
            return 0;
        case WM_NCHITTEST: {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &p);
            RECT client{};
            GetClientRect(hwnd, &client);
            return contains(p.x, p.y, client.right) ? HTCLIENT : HTTRANSPARENT;
        }
        default:
            return self->app_proc(hwnd, msg, wp, lp);
    }
}

bool BallWindow::contains(int x, int y, int extent) {
    const float r = static_cast<float>(extent) * 0.5f;
    const float dx = static_cast<float>(x) - r, dy = static_cast<float>(y) - r;
    return dx * dx + dy * dy <= r * r;
}

std::wstring ball_value_text(const burndot::PanelModel& model) {
    if (model.ball == burndot::BallVisual::Failed) return L"!";
    if (model.ball == burndot::BallVisual::NoLogs) return L"—";
    if (model.ball == burndot::BallVisual::Scanning) {
        if (model.progress_total <= 0) return L"…";
        return std::to_wstring(model.progress_done * 100 / std::max(model.progress_total, 1)) + L"%";
    }
    if (model.ball_show_tokens) return widen(burndot::compact_count(model.ball_tokens));
    std::string money = money_short(model.ball_cost);
    if (model.ball_approximate) money.insert(money.begin(), '~');
    return widen(money);
}

void BallWindow::paint(ID2D1RenderTarget& rt, const burndot::PanelModel& model, IDWriteTextFormat* font,
                       IDWriteTextFormat* caption_font, std::wstring_view value, std::wstring_view caption) {
    using burndot::BallVisual;
    const bool scanning = model.ball == BallVisual::Scanning || model.ball == BallVisual::Refreshing;
    const auto ring = model.ball == BallVisual::Failed               ? Role::Error
                      : scanning || model.ball == BallVisual::NoLogs ? Role::Border
                                                                     : Role::Success;
    ID2D1SolidColorBrush* brush = nullptr;
    if (FAILED(rt.CreateSolidColorBrush(D2D1::ColorF(theme::color(Role::SurfaceRaised)), &brush))) return;
    const D2D1_ELLIPSE face{{32, 32}, 30, 30};
    rt.FillEllipse(face, brush);
    brush->SetColor(D2D1::ColorF(theme::color(ring)));
    rt.DrawEllipse(face, brush, theme::high_contrast() ? 2.f : theme::skin.metrics.ball_rim_width);
    brush->SetColor(D2D1::ColorF(theme::color(Role::Accent)));
    if (scanning && model.progress_total > 0)
        progress_arc(rt, brush, 30,
                     359.f * static_cast<float>(model.progress_done) / static_cast<float>(model.progress_total));
    if (model.ball == BallVisual::Attention) rt.FillEllipse({{53.21f, 10.79f}, 4, 4}, brush);
    brush->Release();
    Canvas canvas(&rt);
    canvas.text(value, font, {4, model.show_caption ? 16.f : 4.f, 60, model.show_caption ? 40.f : 60.f}, Role::Ink);
    if (model.show_caption) canvas.text(caption, caption_font, {6, 36, 58, 52}, Role::InkMuted);
}

void BallWindow::present(HWND hwnd, HDC screen, HDC surface, int extent, int opacity_percent) {
    RECT rect{};
    GetWindowRect(hwnd, &rect);
    POINT origin{rect.left, rect.top}, source{};
    SIZE size{extent, extent};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>((255 * opacity_percent + 50) / 100), AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, screen, &origin, &size, surface, &source, 0, &blend, ULW_ALPHA);
}
}  // namespace ui
