#include "dpi.hpp"
namespace ui {
UINT dpi_for_monitor(HMONITOR monitor) {
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    HMODULE lib = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    UINT x = 96, y = 96;
    if (lib) {
        auto fn = function_cast<Fn>(GetProcAddress(lib, "GetDpiForMonitor"));
        if (!fn || !monitor || FAILED(fn(monitor, 0, &x, &y)) || !x) x = 96;
        FreeLibrary(lib);
    }
    return x;
}
void adjust_frame(RECT& rect, DWORD style, DWORD exstyle, UINT dpi) {
    using Fn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    auto fn = function_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    if (fn)
        fn(&rect, style, FALSE, exstyle, dpi);
    else
        AdjustWindowRectEx(&rect, style, FALSE, exstyle);
}
burndot::WorkArea work_of(HMONITOR monitor) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);
    return {info.rcWork.left, info.rcWork.top, info.rcWork.right, info.rcWork.bottom};
}
void enable_dpi_awareness() {
    using Fn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    auto fn = function_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));
    if (fn) fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}
}  // namespace ui
