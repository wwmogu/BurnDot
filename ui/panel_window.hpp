#pragma once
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
    void controls(ID2D1RenderTarget*, IDWriteTextFormat*, const Labels&, int selected_range, int selected_mode) const;
    void overlay(ID2D1RenderTarget*) const;
    void publish_access(HWND hwnd, std::wstring name, const std::function<std::wstring(int)>& name_of) const;

private:
    static constexpr int scroll_action = 64;
    std::shared_ptr<ScrollArea> scroll = std::make_shared<ScrollArea>(scroll_action);
    PillGroup pills, rows;
    SegmentedControl modes;
    std::vector<burndot::DipRect> scroll_rows;
    void reveal_focus();
};
}  // namespace ui
