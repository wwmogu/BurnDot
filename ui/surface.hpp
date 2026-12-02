#pragma once
#include <d2d1.h>

namespace ui {
// A top-down premultiplied BGRA DIB for UpdateLayeredWindow. The bitmap
// must be deselected before deletion, including partial creation failures.
struct Surface {
    HDC dc{};
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    ID2D1DCRenderTarget* target{};
    int width = 0, height = 0;
    Surface() = default;
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    ~Surface() { reset(); }
    void reset();
    bool ensure(ID2D1Factory*, HDC screen, int w, int h, UINT dpi);
};
}  // namespace ui
