#pragma once
#include "access.hpp"
#include "widget_container.hpp"
#include <array>

namespace ui {
class PanelWindow : public WidgetContainer {
public:
    std::function<void(HWND, int)> activate;
    std::function<void()> repaint;
    std::function<bool()> keep_open;
    std::function<void()> copy_text;
    int scroll_offset() const { return scroll->offset(); }
    void reset_scroll() { scroll->scroll_by(-scroll_offset()); }
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    void layout(const burndot::PanelLayout&);
    int hit(float x, float y) const;
    void tab(bool backwards);
    // Paints the widgets that draw themselves (the row scroll bar); paint_card draws the rest.
    void controls(ID2D1RenderTarget*) const;
    void overlay(ID2D1RenderTarget*) const;
    // `describe` gives each control's accessible name (empty: not published), role (0: push button),
    // value and state.
    void publish_access(HWND hwnd, std::wstring name, const std::function<AccessItem(int)>& describe) const;

private:
    static constexpr int scroll_action = 64;
    std::shared_ptr<ScrollArea> scroll = std::make_shared<ScrollArea>(scroll_action, true);
    PillGroup pills, rows;
    // The scrolling rows and the Inactive row, by hit id, in content coordinates.
    std::vector<burndot::PanelBox> scroll_rows;
    burndot::PanelLayout layout_;  // the last layout, for placing the hover and focus rings
    void reveal_focus();
};
}  // namespace ui
