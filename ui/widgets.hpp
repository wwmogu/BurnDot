#pragma once
#include "burndot/panel_layout.hpp"

namespace ui {
inline bool contains(burndot::DipRect r, float x, float y) {
    return x >= r.x && y >= r.y && x < r.right() && y < r.bottom();
}
struct Interaction {
    int hover = 0, press = 0, focus = 0;
    void down(int id) { press = focus = id; }
    int up(int id) {
        const int action = press == id ? id : 0;
        press = 0;
        return action;
    }
    void tab(const std::vector<int>& order, bool backwards) {
        if (order.empty()) {
            focus = 0;
            return;
        }
        auto it = std::find(order.begin(), order.end(), focus);
        if (backwards)
            focus = it == order.begin() || it == order.end() ? order.back() : *(it - 1);
        else
            focus = it == order.end() || ++it == order.end() ? order.front() : *it;
    }
};
}  // namespace ui
