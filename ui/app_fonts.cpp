// DirectWrite text formats shared by the ball and the card.

#include "app.hpp"

namespace app {

void release_format(IDWriteTextFormat*& format) {
    if (format) format->Release();
    format = nullptr;
}

void rebuild_fonts() {
    release_format(g.ball_font);
    release_format(g.ball_caption_font);
    release_format(g.title_font);
    release_format(g.hero_font);
    release_format(g.body_font);
    release_format(g.small_font);
    release_format(g.tag_font);
    if (!g.dwrite) return;
    // Sizes are DIPs. The render target's per-monitor DPI turns them into pixels.
    auto make = [&](float size, DWRITE_FONT_WEIGHT weight, IDWriteTextFormat** out) {
        g.dwrite->CreateTextFormat(font_family(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                   size, L"", out);
        if (*out) (*out)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };
    make(15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &g.ball_font);
    make(9.0f, DWRITE_FONT_WEIGHT_NORMAL, &g.ball_caption_font);
    make(18.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &g.title_font);
    make(28.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &g.hero_font);
    make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, &g.body_font);
    make(11.0f, DWRITE_FONT_WEIGHT_NORMAL, &g.small_font);
    make(10.0f, DWRITE_FONT_WEIGHT_NORMAL, &g.tag_font);
    if (g.ball_font) {
        g.ball_font->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        g.ball_font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (g.ball_caption_font) {
        g.ball_caption_font->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        g.ball_caption_font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

}  // namespace app
