// DirectWrite text formats shared by the ball and the card.

#include "app.hpp"
#include "text_formats.hpp"

namespace app {

void release_format(IDWriteTextFormat*& format) {
    if (format) format->Release();
    format = nullptr;
}

void rebuild_fonts() {
    ui::TextFormats old{g.ball_font,  g.ball_caption_font, g.title_font,  g.hero_font, g.body_font,
                        g.small_font, g.tag_font,          g.strong_font, g.icon_font};
    ui::release_text_formats(old);
    const auto fonts = ui::create_text_formats(g.dwrite, font_family());
    g.ball_font = fonts.ball;
    g.ball_caption_font = fonts.ball_caption;
    g.title_font = fonts.title;
    g.hero_font = fonts.hero;
    g.body_font = fonts.body;
    g.small_font = fonts.detail;
    g.tag_font = fonts.tag;
    g.strong_font = fonts.strong;
    g.icon_font = fonts.icon;
}

}  // namespace app
