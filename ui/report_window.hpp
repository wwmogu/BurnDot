#pragma once
#include "dialog_paint.hpp"
namespace ui {
struct ReportWindow {
    HWND hwnd{}, edit{};
    HFONT font{};
    std::function<void(HWND, HWND, int)> action;
    std::wstring (*translate)(const char*){};
    void show(HWND owner, HINSTANCE instance, const std::wstring& text, const DialogStyle&,
              void (*place)(HWND, DWORD, DWORD));
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
};
}  // namespace ui
