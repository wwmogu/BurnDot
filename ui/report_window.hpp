#pragma once
// "Report a problem": a small window showing exactly the text that Copy and Save put out (the scrubbed
// problem report), read-only and selectable, under a line saying that paths and names are removed and
// that nothing is sent. Open GitHub opens a blank new-issue page; the report never goes into the URL.
#include "dialog_paint.hpp"
#include <functional>
#include <string>
namespace ui {
struct ReportWindow {
    // The buttons' ids, in order.
    enum Action { Copy = 2, Save = 3, OpenGitHub = 4, Close = 5 };
    HWND hwnd{}, edit{};
    HFONT font{};
    DialogStyle style{};
    std::wstring hint;  // the line above the report
    // Copy, Save and OpenGitHub; `text` is the report as shown.
    std::function<void(HWND, const std::wstring& text, int action)> action;
    std::wstring (*translate)(const char*){};
    void show(HWND owner, HINSTANCE instance, const std::wstring& text, const DialogStyle&,
              void (*place)(HWND, DWORD, DWORD));
    void relabel();  // after a language change
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
};
}  // namespace ui
