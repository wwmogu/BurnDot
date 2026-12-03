#pragma once
#include <cstring>
#include <windows.h>
#include "burndot/geometry.hpp"

namespace ui {
template <class Fn>
Fn function_cast(FARPROC raw) {
    Fn fn{};
    static_assert(sizeof(fn) == sizeof(raw));
    std::memcpy(&fn, &raw, sizeof(fn));
    return fn;
}
inline int pixels(int dip, UINT dpi) { return MulDiv(dip, static_cast<int>(dpi), 96); }
inline float dips(int px, UINT dpi) { return static_cast<float>(px) * 96.f / static_cast<float>(dpi ? dpi : 96); }
inline UINT window_dpi(HWND hwnd) {
    const UINT dpi = hwnd ? GetDpiForWindow(hwnd) : 0;
    return dpi ? dpi : 96;
}
// Whether a pointer that moved (dx, dy) pixels from where the button went down is a drag: past the
// system drag rectangle (SM_CXDRAG, SM_CYDRAG) at the window's DPI.
inline bool past_drag_threshold(HWND hwnd, int dx, int dy) {
    const UINT dpi = window_dpi(hwnd);
    return burndot::pointer_is_drag(dx, 0, GetSystemMetricsForDpi(SM_CXDRAG, dpi)) ||
           burndot::pointer_is_drag(0, dy, GetSystemMetricsForDpi(SM_CYDRAG, dpi));
}
inline void suggested_rect(HWND hwnd, LPARAM lparam) {
    const auto& r = *reinterpret_cast<const RECT*>(lparam);
    SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE | SWP_NOZORDER);
}
UINT dpi_for_monitor(HMONITOR);
void adjust_frame(RECT&, DWORD style, DWORD exstyle, UINT dpi);
burndot::WorkArea work_of(HMONITOR);
void enable_dpi_awareness();
}  // namespace ui
