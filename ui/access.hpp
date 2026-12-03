#pragma once
#include <string>
#include <vector>
#include <windows.h>
#include <oleacc.h>

namespace ui {
struct AccessItem {
    std::wstring name;
    long role = 0;
    std::wstring value;  // accValue, such as the current choice of a menu button; empty for none
    long state = 0;      // STATE_SYSTEM_* flags added to FOCUSABLE, such as EXPANDED or COLLAPSED
    bool focused = false;  // holds the keyboard focus while the window has it (owner-drawn controls)
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

// Replaces the client IAccessible. Children are simple elements in client DIPs.
void access_publish(HWND hwnd, std::wstring name, long role, std::vector<AccessItem> items);
// Raises a WinEvent (EVENT_OBJECT_FOCUS, EVENT_OBJECT_VALUECHANGE, ...) for item `index` (0-based) of
// the last access_publish on `hwnd`.
void access_notify(HWND hwnd, DWORD event, std::size_t index);
bool access_wm_getobject(HWND hwnd, WPARAM wp, LPARAM lp, LRESULT& result);
}  // namespace ui
