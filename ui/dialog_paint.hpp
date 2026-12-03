#pragma once
#include "widget_paint.hpp"
#include "dpi.hpp"
#include <commctrl.h>

namespace ui {
// Resources belong to the application; the callbacks follow font replacement on language changes.
struct DialogStyle {
    ID2D1Factory* factory;
    IDWriteTextFormat* (*font)();
};
template <class Draw>
bool draw_dialog(HWND hwnd, HDC dc, DialogStyle style, const Draw& draw) {
    RECT client{};
    GetClientRect(hwnd, &client);
    if (!style.factory || client.right <= 0 || client.bottom <= 0) return false;
    const auto dpi = window_dpi(hwnd);
    const auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        static_cast<float>(dpi), static_cast<float>(dpi));
    ID2D1DCRenderTarget* target = nullptr;
    if (FAILED(style.factory->CreateDCRenderTarget(&props, &target))) return false;
    bool ok = false;
    if (SUCCEEDED(target->BindDC(dc, &client))) {
        target->BeginDraw();
        target->Clear(D2D1::ColorF(theme::color(Role::Surface)));
        Canvas canvas(target);
        draw(canvas, style.font(), D2D1::RectF(0, 0, dips(client.right, dpi), dips(client.bottom, dpi)));
        ok = SUCCEEDED(target->EndDraw());
    }
    target->Release();
    return ok;
}
void style_control(HWND hwnd, const DialogStyle& style, bool button);
LRESULT erase_dialog(HWND window, WPARAM dc);
}  // namespace ui
