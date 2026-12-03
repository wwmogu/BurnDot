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
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

// Replaces the client IAccessible. Children are simple elements in client DIPs.
void access_publish(HWND hwnd, std::wstring name, long role, std::vector<AccessItem> items);
bool access_wm_getobject(HWND hwnd, WPARAM wp, LPARAM lp, LRESULT& result);
}  // namespace ui
