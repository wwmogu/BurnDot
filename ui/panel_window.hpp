#pragma once
#include "access.hpp"
#include "widget_container.hpp"
#include <array>

namespace ui {
class PanelWindow : public WidgetContainer {
public:
    std::function<void(HWND, int)> activate;
    std::function<void()> repaint;
    std::function<void()> copy_text;
    // Dragging the empty part of the header moves the ball and the card together. `drag_move` gets the
    // pointer's offset in screen pixels from where the button went down; `drag_end` follows a drag, or
    // a lost capture during one. `dpi_changed` follows WM_DPICHANGED, after the window took its new rect.
    std::function<void()> drag_begin, drag_end, dpi_changed;
    std::function<void(int, int)> drag_move;
    bool header_dragging() const { return header_drag_; }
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
    // The header's drag handle: from its left edge to the first icon button, in card DIPs.
    burndot::DipRect drag_handle() const;
    bool header_down_ = false;  // the button went down on the drag handle
    bool header_drag_ = false;  // ... and the pointer has moved past the drag threshold
    POINT header_origin_{};     // screen position where it went down
    void end_header_drag();
    void reveal_focus();
};
}  // namespace ui
