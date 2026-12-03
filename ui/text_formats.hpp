#pragma once
#include <dwrite.h>

namespace ui {
// The DirectWrite text formats of the ball and the card. Sizes are DIPs; the render target's DPI
// turns them into pixels. Shared by the app and the off-screen card renderer so both use the same fonts.
struct TextFormats {
    IDWriteTextFormat* ball = nullptr;
    IDWriteTextFormat* ball_caption = nullptr;
    IDWriteTextFormat* title = nullptr;
    IDWriteTextFormat* hero = nullptr;
    IDWriteTextFormat* body = nullptr;
    IDWriteTextFormat* detail = nullptr;  // "small" is a macro in the Windows headers.
    IDWriteTextFormat* tag = nullptr;
    IDWriteTextFormat* strong = nullptr;  // body size, semibold: the selected period
    IDWriteTextFormat* icon = nullptr;    // Segoe MDL2 Assets: the card's icon buttons and notice sign
};

// Creates every format in `family`. A format that cannot be created stays null.
inline TextFormats create_text_formats(IDWriteFactory* factory, const wchar_t* family) {
    TextFormats out;
    if (!factory) return out;
    auto make = [&](float size, DWRITE_FONT_WEIGHT weight, IDWriteTextFormat** format, const wchar_t* face = nullptr) {
        factory->CreateTextFormat(face ? face : family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                  DWRITE_FONT_STRETCH_NORMAL, size, L"", format);
        if (*format) (*format)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };
    make(15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &out.ball);
    make(10.0f, DWRITE_FONT_WEIGHT_NORMAL, &out.ball_caption);
    make(15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &out.title);
    make(29.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &out.hero);
    make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, &out.body);
    make(11.0f, DWRITE_FONT_WEIGHT_NORMAL, &out.detail);
    make(10.0f, DWRITE_FONT_WEIGHT_NORMAL, &out.tag);
    make(13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &out.strong);
    make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, &out.icon, L"Segoe MDL2 Assets");
    for (auto* centered : {out.ball, out.ball_caption, out.icon}) {
        if (!centered) continue;
        centered->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        centered->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    return out;
}

inline void release_text_formats(TextFormats& formats) {
    for (auto** format : {&formats.ball, &formats.ball_caption, &formats.title, &formats.hero, &formats.body,
                          &formats.detail, &formats.tag, &formats.strong, &formats.icon}) {
        if (*format) (*format)->Release();
        *format = nullptr;
    }
}
}  // namespace ui
