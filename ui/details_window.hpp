#pragma once
#include "details_model.hpp"
#include <windows.h>
namespace ui {
// Structured body of the modeless Details window. The owner retains the action footer.
struct DialogStyle;
class DetailsWindow {
public:
    static HWND create(HWND owner, HINSTANCE instance, const DialogStyle& style);
    static void update(HWND view, DetailSections sections, std::wstring raw, std::string language, std::wstring notice);
    static void collapse(HWND view);
};
}  // namespace ui
