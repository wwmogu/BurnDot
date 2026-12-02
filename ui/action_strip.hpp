#pragma once
#include "dialog_paint.hpp"
namespace ui {
// One HWND tab stop bridges the native editor and a row of Canvas buttons.
class ActionStrip {
public:
    static constexpr int control_id = 55;
    static HWND create(HWND parent, const DialogStyle& style, int first, std::vector<std::wstring> labels);
    static void caption(HWND strip, int action, std::wstring text);
    static void select(HWND strip, bool selected);
};
}  // namespace ui
