#pragma once

#include "theme.hpp"
#include <d2d1.h>
#include <dwrite.h>
#include <string_view>

namespace ui {
// A brush is valid only on the render target that created it.
class Canvas {
public:
    explicit Canvas(ID2D1RenderTarget* target) : target_(target) {
        target_->CreateSolidColorBrush(D2D1::ColorF(0u), &brush_);
    }

    ~Canvas() {
        if (brush_) {
            brush_->Release();
        }
    }

    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    static float width(IDWriteFactory* factory, IDWriteTextFormat* font, std::wstring_view text) {
        if (!factory || !font || text.empty()) return 0;

        constexpr float layout_width = 1000.f;
        constexpr float layout_height = 40.f;
        constexpr float fallback_glyph_width = 6.f;
        IDWriteTextLayout* layout = nullptr;
        const HRESULT result = factory->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), font,
                                                         layout_width, layout_height, &layout);
        if (FAILED(result)) {
            return static_cast<float>(text.size()) * fallback_glyph_width;
        }
        DWRITE_TEXT_METRICS metrics{};
        layout->GetMetrics(&metrics);
        layout->Release();
        return metrics.width;
    }

    void round(D2D1_RECT_F rect, float radius, Role color, bool outline = false) {
        if (!brush_) return;
        brush_->SetColor(D2D1::ColorF(theme::color(color)));
        const auto shape = D2D1::RoundedRect(rect, radius, radius);
        if (outline) {
            target_->DrawRoundedRectangle(shape, brush_, theme::high_contrast() ? 2.0f : 1.0f);
        } else {
            target_->FillRoundedRectangle(shape, brush_);
        }
    }

    void centered(std::wstring_view label, IDWriteTextFormat* font, D2D1_RECT_F rect, Role color) {
        aligned(label, font, rect, color, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    // Text aligned horizontally as asked and centred vertically in `rect`.
    void aligned(std::wstring_view label, IDWriteTextFormat* font, D2D1_RECT_F rect, Role color,
                 DWRITE_TEXT_ALIGNMENT alignment) {
        if (!font) return;
        const auto horizontal = font->GetTextAlignment();
        const auto vertical = font->GetParagraphAlignment();
        font->SetTextAlignment(alignment);
        font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        text(label, font, rect, color);
        font->SetTextAlignment(horizontal);
        font->SetParagraphAlignment(vertical);
    }
    void line(D2D1_POINT_2F from, D2D1_POINT_2F to, Role color, float width = 1.0f) {
        if (!brush_) return;
        brush_->SetColor(D2D1::ColorF(theme::color(color)));
        target_->DrawLine(from, to, brush_, width);
    }
    // A plain filled rectangle (square ends), e.g. bar segments and hairlines.
    void fill(D2D1_RECT_F rect, Role color) {
        if (!brush_) return;
        brush_->SetColor(D2D1::ColorF(theme::color(color)));
        target_->FillRectangle(rect, brush_);
    }
    ID2D1RenderTarget* target() const { return target_; }
    ID2D1SolidColorBrush* brush(Role color) {
        if (brush_) brush_->SetColor(D2D1::ColorF(theme::color(color)));
        return brush_;
    }
    void text(std::wstring_view label, IDWriteTextFormat* font, D2D1_RECT_F rect, Role color) {
        if (!brush_ || !font || label.empty()) return;
        brush_->SetColor(D2D1::ColorF(theme::color(color)));
        target_->DrawText(label.data(), static_cast<UINT32>(label.size()), font, rect, brush_,
                          D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

private:
    ID2D1RenderTarget* target_;
    ID2D1SolidColorBrush* brush_ = nullptr;
};
}  // namespace ui
