#pragma once
#include "widget_paint.hpp"
namespace ui {
class WidgetContainer {
public:
    Interaction input;
    int hit_widget(float x, float y) const {
        for (const auto& w : widgets)
            if (w->hit(x, y)) return w->id;
        return 0;
    }
    void focus_next(bool previous) { input.tab(focus_order, previous); }
    void pointer_down(float x, float y) { input.down(hit_widget(x, y)); }
    int pointer_up(float x, float y) { return input.up(hit_widget(x, y)); }
    int focused_action() const {
        for (const auto& w : widgets)
            if (w->id == input.focus) return w->id;
        return 0;
    }

protected:
    std::vector<std::shared_ptr<Button>> widgets;
    std::vector<int> focus_order;
};
}  // namespace ui
