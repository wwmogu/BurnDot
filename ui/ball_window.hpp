#pragma once
#include "draw.hpp"
#include "burndot/panel_model.hpp"
#include <string>

namespace ui {
// The number or mark the ball shows for this model: cost, tokens, scan progress, or a status sign.
std::wstring ball_value_text(const burndot::PanelModel& model);

class BallWindow {
public:
    bool down = false, dragging = false, hovering = false;
    std::function<void(HWND)> begin_drag;
    std::function<void(int, int)> move;
    std::function<void()> repaint, enter, leave, drop, click;
    WNDPROC app_proc = nullptr;
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    static bool contains(int x, int y, int extent);
    // `text`: the pixel text the pixel style draws the value and caption with; `chinese`: the interface
    // language is Chinese.
    static void paint(ID2D1RenderTarget&, const burndot::PanelModel&, IDWriteTextFormat* value_font,
                      IDWriteTextFormat* caption_font, std::wstring_view value, std::wstring_view caption,
                      PixelText& text, bool chinese);
    static void present(HWND, HDC screen, HDC surface, int extent, int opacity_percent);

private:
    POINT pointer_origin{}, window_origin{};
};
}  // namespace ui
