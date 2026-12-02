#include "surface.hpp"

namespace ui {
void Surface::reset() {
    if (target) target->Release();
    if (previous && previous != HGDI_ERROR) SelectObject(dc, previous);
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
    target = nullptr;
    previous = nullptr;
    bitmap = nullptr;
    dc = nullptr;
    width = height = 0;
}
bool Surface::ensure(ID2D1Factory* factory, HDC screen, int w, int h, UINT dpi) {
    if (!factory || !screen) return false;
    if (target && w == width && h == height) {
        target->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
        return true;
    }
    reset();
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    dc = CreateCompatibleDC(screen);
    bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !dc) {
        reset();
        return false;
    }
    previous = SelectObject(dc, bitmap);
    if (!previous || previous == HGDI_ERROR) {
        reset();
        return false;
    }
    const auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        static_cast<float>(dpi), static_cast<float>(dpi));
    if (FAILED(factory->CreateDCRenderTarget(&props, &target))) {
        reset();
        return false;
    }
    width = w;
    height = h;
    return true;
}
}  // namespace ui
