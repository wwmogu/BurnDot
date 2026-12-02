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

    void round(D2D1_RECT_F rect, float radius, unsigned color, bool outline = false) {
        if (!brush_) return;
        brush_->SetColor(D2D1::ColorF(theme::adapt(color)));
        const auto shape = D2D1::RoundedRect(rect, radius, radius);
        if (outline) {
            target_->DrawRoundedRectangle(shape, brush_, theme::high_contrast() ? 2.0f : 1.0f);
        } else {
            target_->FillRoundedRectangle(shape, brush_);
        }
    }

    void centered(std::wstring_view label, IDWriteTextFormat* font, D2D1_RECT_F rect, unsigned color) {
        if (!font) return;
        const auto horizontal = font->GetTextAlignment();
        const auto vertical = font->GetParagraphAlignment();
        font->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        text(label, font, rect, color);
        font->SetTextAlignment(horizontal);
        font->SetParagraphAlignment(vertical);
    }
    void text(std::wstring_view label, IDWriteTextFormat* font, D2D1_RECT_F rect, unsigned color) {
        if (!brush_ || !font || label.empty()) return;
        brush_->SetColor(D2D1::ColorF(theme::adapt(color)));
        target_->DrawText(label.data(), static_cast<UINT32>(label.size()), font, rect, brush_,
                          D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

private:
    ID2D1RenderTarget* target_;
    ID2D1SolidColorBrush* brush_ = nullptr;
};
}  // namespace ui
