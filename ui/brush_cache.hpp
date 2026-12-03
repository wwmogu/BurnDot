#pragma once
#include "theme.hpp"
#include <d2d1.h>
#include <map>
namespace ui {
// Target-local colors. Clear before replacing or releasing the render target.
class BrushCache {
    std::map<unsigned, ID2D1SolidColorBrush*> colors_;

public:
    BrushCache() = default;
    BrushCache(const BrushCache&) = delete;
    BrushCache& operator=(const BrushCache&) = delete;
    ~BrushCache() { clear(); }
    void clear() {
        for (auto entry : colors_) entry.second->Release();
        colors_.clear();
    }
    ID2D1SolidColorBrush* get(ID2D1RenderTarget* target, Role role) {
        const unsigned rgb = theme::color(role);
        const auto it = colors_.find(rgb);
        if (it != colors_.end()) return it->second;
        ID2D1SolidColorBrush* brush = nullptr;
        if (FAILED(target->CreateSolidColorBrush(D2D1::ColorF(rgb), &brush))) return nullptr;
        colors_.emplace(rgb, brush);
        return brush;
    }
};
}  // namespace ui
