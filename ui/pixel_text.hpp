#pragma once
// The pixel style's text on Direct2D targets: Latin from the built-in glyph sets and Chinese from the
// hand-made bitmap strikes of the system font SimSun, on whole device pixels. Which set, cell and strike a
// role uses, and where each piece of a line goes, come from the pure core (burndot/pixel_text.hpp); this
// class only rasterises the Chinese runs with GDI (anti-aliasing off, so GDI uses the bitmap strikes) and
// fills the cells.
//
// Measuring and drawing go through the same prepared line, so a layout made from measure() is what draw()
// paints. A string the pixel text cannot draw whole (a character neither in the glyph sets nor a Chinese
// character SimSun has, or no SimSun at all) is not prepared, and the caller uses the smooth text path for
// the whole string; nothing is dropped or replaced.
//
// One object is owned beside the Direct2D resources it draws with (the app's, the card renderer's). It keeps
// a memory DC, the SimSun fonts and up to kMaxRuns rasterised Chinese runs; release() frees them with the
// device resources, and they are made again on the next use. Not thread-safe: paint on one thread.

#include "burndot/pixel_text.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

namespace ui {

class PixelText {
public:
    // The most Chinese runs kept rasterised; the cache is emptied when it would grow past this.
    static constexpr std::size_t kMaxRuns = 256;

    PixelText() = default;
    // Probes `face` instead of SimSun: for ui/card_shots.cpp, which names a face that does not exist to check
    // the fallback to the smooth text path.
    explicit PixelText(std::wstring face) : face_(std::move(face)) {}
    ~PixelText() { release(); }
    PixelText(const PixelText&) = delete;
    PixelText& operator=(const PixelText&) = delete;

    // Frees the GDI objects and the rasterised runs.
    void release();

    // SimSun's sizes with hand-made bitmaps (its EBLC table), ascending; empty without SimSun.
    std::span<const int> strikes();
    // Whether Chinese can be rasterised: SimSun itself (not a substitute) with at least one strike. Probed
    // once; a failed probe stays failed until release(), and Chinese then uses the smooth text path.
    bool ready();

    // A line ready to draw: its style, the laid out pieces, and its height around the baseline.
    struct Line {
        burndot::PixelTextStyle style;
        burndot::PixelLine line;
        int cap = 0;      // device pixels from the baseline up to the capitals' top
        int ascent = 0;   // device pixels the line reaches above the baseline
        int descent = 0;  // and below it
    };

    // `text` in `role` at `scale` device pixels per DIP; `chinese`: the interface language is Chinese.
    // nullopt when the string has no pixel layout.
    std::optional<Line> prepare(std::wstring_view text, burndot::PixelTextRole role, float scale, bool chinese);
    // The same with the style already chosen (the ball's value).
    std::optional<Line> prepare(std::wstring_view text, const burndot::PixelTextStyle& style);

    // Device pixels [x0, x1) x [y0, y1).
    struct Box {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };

    // Fills the line's cells with its left edge at device column `left` and its baseline under device row
    // `baseline - 1`. The target's units are DIPs; anti-aliasing is turned off while drawing. Returns the
    // box of the pixels it filled (empty for a blank line).
    Box draw(ID2D1RenderTarget& rt, ID2D1Brush* brush, const Line& line, int left, int baseline, float scale);

    // The smooth text format's role.
    static burndot::PixelTextRole role_of(IDWriteTextFormat* font);

    // As Canvas::text draws with `font` in `rect` (DIPs): the format's horizontal alignment, centred
    // vertically when its paragraph alignment is centre, else at the top, clipped to `rect`. False, with
    // nothing drawn, when the string has no pixel layout.
    bool draw_in(ID2D1RenderTarget& rt, ID2D1Brush* brush, std::wstring_view text, IDWriteTextFormat* font,
                 D2D1_RECT_F rect, bool chinese);
    // The width in DIPs draw_in gives `text`, or nullopt when it has no pixel layout.
    std::optional<float> width(ID2D1RenderTarget& rt, IDWriteTextFormat* font, std::wstring_view text, bool chinese);

    // For the off-screen renderer's layout checks (ui/card_shots.cpp): when set, draw_in adds each line it
    // draws, with the pixels it filled, its clip rectangle and its colour (0xRRGGBB).
    struct Drawn {
        std::wstring text;
        Box ink;
        Box clip;
        unsigned rgb = 0;
    };
    std::vector<Drawn>* audit = nullptr;

private:
    struct Mask {
        int width = 0;   // the run's advance in strike pixels
        int height = 0;  // ascent + descent
        int ascent = 0;
        std::vector<std::uint8_t> on;  // width x height, row-major
        bool at(int x, int y) const {
            return x >= 0 && y >= 0 && x < width && y < height && on[static_cast<std::size_t>(y * width + x)] != 0;
        }
    };
    struct Strike {
        HFONT font = nullptr;
        int ascent = 0;
        int descent = 0;
    };
    bool give_up();
    const Strike* strike(int ppem);
    // The run rasterised at `ppem`, or nullptr when SimSun lacks a character of it.
    const Mask* mask(std::u32string_view run, int ppem);
    std::optional<Line> finish(std::u32string_view text, const burndot::PixelTextStyle& style);

    std::wstring face_ = L"SimSun";
    bool probed_ = false;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ old_bitmap_ = nullptr;
    HGDIOBJ old_font_ = nullptr;  // the DC's own font, selected back before the fonts are deleted
    std::uint32_t* bits_ = nullptr;
    int bits_width_ = 0, bits_height_ = 0;
    std::vector<int> strikes_;
    std::map<int, Strike> fonts_;
    std::map<std::pair<std::u32string, int>, std::optional<Mask>> runs_;
};

}  // namespace ui
