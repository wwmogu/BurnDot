#pragma once
#include "theme.hpp"
#include <bit>
#include <windows.h>
#include <oleacc.h>
#include <dwmapi.h>
#include <commctrl.h>
#include <map>

namespace ui {
// A dark title bar with the dark palette, a light one with the light palette.
inline void themed_caption(HWND w) {
    const BOOL enabled = theme::light() ? FALSE : TRUE;
    const auto dll = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) return;
    const auto set = std::bit_cast<decltype(&DwmSetWindowAttribute)>(GetProcAddress(dll, "DwmSetWindowAttribute"));
    if (set) set(w, 20, &enabled, sizeof(enabled));
    FreeLibrary(dll);
}
// The application icon (resource 1) at `size` pixels, scaled down from the best image in the icon. Kept
// for the run, one per size, so windows can share it.
inline HICON app_icon(int size) {
    static std::map<int, HICON> loaded;
    HICON& icon = loaded[size];
    if (!icon) LoadIconWithScaleDown(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), size, size, &icon);
    return icon;
}
// Gives a window BurnDot's icon in its title bar (small) and on the taskbar and Alt+Tab (big), at the
// window's DPI. Call after creating it and on WM_DPICHANGED.
inline void set_app_icons(HWND w) {
    const UINT dpi = GetDpiForWindow(w);
    if (HICON big = app_icon(GetSystemMetricsForDpi(SM_CXICON, dpi)))
        SendMessageW(w, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big));
    if (HICON little = app_icon(GetSystemMetricsForDpi(SM_CXSMICON, dpi)))
        SendMessageW(w, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(little));
}
// Colours for a native edit, list or static control (WM_CTLCOLOR*).
inline LRESULT themed_field(WPARAM wp, Role text = Role::Ink) {
    auto dc = reinterpret_cast<HDC>(wp);
    const auto bg = theme::colorref(Role::SurfaceRaised);
    SetTextColor(dc, theme::colorref(text));
    SetBkColor(dc, bg);
    SetDCBrushColor(dc, bg);
    return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
}
// Dynamic annotations are consumed by the standard MSAA/UIA proxy.
inline void accessible_property(HWND w, const wchar_t* name, LONG role = 0) {
    // SDK MSAA property GUIDs (not exported by oleacc.lib).
    constexpr GUID acc_name = {0x608d3df8, 0x8128, 0x4aa7, {0xa4, 0x28, 0xf5, 0x5e, 0x49, 0x26, 0x72, 0x91}};
    constexpr GUID acc_role = {0xcb905ff2, 0x7bd1, 0x4c05, {0xb3, 0xc8, 0xe6, 0xc2, 0x41, 0x36, 0x4d, 0x70}};
    IAccPropServices* p = nullptr;
    // Explicit GUIDs: MinGW's __uuidof(CAccPropServices) does not link.
    constexpr GUID clsid_acc = {0xb5f8350b, 0x0548, 0x48b1, {0xa6, 0xee, 0x88, 0xbd, 0x00, 0xb4, 0xa5, 0xe7}};
    constexpr GUID iid_acc = {0x6e26e776, 0x04f0, 0x495d, {0x80, 0xe4, 0x33, 0x30, 0x35, 0x2e, 0x31, 0x69}};
    if (!w || FAILED(CoCreateInstance(clsid_acc, nullptr, CLSCTX_INPROC_SERVER, iid_acc, reinterpret_cast<void**>(&p))))
        return;
    constexpr auto client = static_cast<DWORD>(OBJID_CLIENT);
    if (name) p->SetHwndPropStr(w, client, CHILDID_SELF, acc_name, name);
    if (role) {
        VARIANT v{};
        v.vt = VT_I4;
        v.lVal = role;
        p->SetHwndProp(w, client, CHILDID_SELF, acc_role, v);
    }
    p->Release();
}
}  // namespace ui
