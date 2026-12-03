#include "burndot/pixel_font.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>

namespace burndot {
namespace {

// A glyph from seven rows of '#' (on) and '.' (off), all of the glyph's width.
constexpr PixelGlyph glyph(char32_t ch, std::array<std::string_view, kPixelGlyphHeight> art) {
    PixelGlyph out;
    out.ch = ch;
    out.width = static_cast<int>(art[0].size());
    for (std::size_t y = 0; y < art.size(); ++y) {
        std::uint8_t bits = 0;
        for (const char c : art[y]) bits = static_cast<std::uint8_t>((bits << 1) | (c == '#' ? 1 : 0));
        out.rows[y] = bits;
    }
    return out;
}

// The ball's value is a cost (`≈$2.86`, `≈$1.2K`), a token count (`2.6M`, `999`), a scan percent
// (`40%`) or ellipsis, or a sign (`!` failed, `–` no logs). `-` is there for a negative count or cost.
// The zero is slashed so that it cannot be read as an eight.
constexpr std::array kGlyphs{
    glyph(U'0', {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."}),
    glyph(U'1', {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."}),
    glyph(U'2', {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}),
    glyph(U'3', {"#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."}),
    glyph(U'4', {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."}),
    glyph(U'5', {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."}),
    glyph(U'6', {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."}),
    glyph(U'7', {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."}),
    glyph(U'8', {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."}),
    glyph(U'9', {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."}),
    glyph(U'.', {".", ".", ".", ".", ".", ".", "#"}),
    glyph(U'%', {"##..#", "##..#", "...#.", "..#..", ".#...", "#..##", "#..##"}),
    glyph(U'K', {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"}),
    glyph(U'M', {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"}),
    glyph(U'B', {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."}),
    glyph(U'$', {"..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."}),
    glyph(U'≈', {".....", ".##.#", "#..#.", ".....", ".##.#", "#..#.", "....."}),  // ≈
    glyph(U'!', {"#", "#", "#", "#", "#", ".", "#"}),
    glyph(U'–', {"....", "....", "....", "####", "....", "....", "...."}),  // – en dash
    glyph(U'-', {"...", "...", "...", "###", "...", "...", "..."}),
    glyph(U'…', {".....", ".....", ".....", ".....", ".....", ".....", "#.#.#"}),  // … ellipsis
};

// Decodes UTF-8; nullopt for a malformed or overlong sequence.
std::optional<std::u32string> decode_utf8(std::string_view text) {
    std::u32string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        int extra = 0;
        char32_t cp = 0;
        if (lead < 0x80) {
            cp = lead;
        } else if ((lead & 0xE0) == 0xC0) {
            extra = 1;
            cp = lead & 0x1Fu;
        } else if ((lead & 0xF0) == 0xE0) {
            extra = 2;
            cp = lead & 0x0Fu;
        } else if ((lead & 0xF8) == 0xF0) {
            extra = 3;
            cp = lead & 0x07u;
        } else {
            return std::nullopt;
        }
        if (i + static_cast<std::size_t>(extra) >= text.size()) return std::nullopt;
        for (int k = 1; k <= extra; ++k) {
            const auto next = static_cast<unsigned char>(text[i + static_cast<std::size_t>(k)]);
            if ((next & 0xC0) != 0x80) return std::nullopt;
            cp = (cp << 6) | (next & 0x3Fu);
        }
        constexpr char32_t kMin[] = {0, 0x80, 0x800, 0x10000};
        if (cp < kMin[extra] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return std::nullopt;
        out.push_back(cp);
        i += static_cast<std::size_t>(extra) + 1;
    }
    return out;
}

// The glyphs of `text`, or an empty list when a character has none.
std::vector<const PixelGlyph*> glyphs_of(std::string_view text) {
    std::vector<const PixelGlyph*> out;
    const auto decoded = decode_utf8(text);
    if (!decoded) return out;
    for (const char32_t ch : *decoded) {
        const PixelGlyph* g = find_pixel_glyph(ch);
        if (!g) return {};
        out.push_back(g);
    }
    return out;
}

int cells_of(const std::vector<const PixelGlyph*>& glyphs) {
    if (glyphs.empty()) return -1;
    int cells = 0;
    for (const PixelGlyph* g : glyphs) cells += g->width;
    return cells + kPixelGlyphGap * static_cast<int>(glyphs.size() - 1);
}

}  // namespace

std::span<const PixelGlyph> pixel_glyphs() { return kGlyphs; }

const PixelGlyph* find_pixel_glyph(char32_t ch) {
    for (const PixelGlyph& g : kGlyphs) {
        if (g.ch == ch) return &g;
    }
    return nullptr;
}

int pixel_text_cells(std::string_view text) { return cells_of(glyphs_of(text)); }

PixelTextLayout layout_pixel_text(std::string_view text, int box_width, int box_height, int preferred_cell) {
    PixelTextLayout out;
    const auto glyphs = glyphs_of(text);
    const int cells = cells_of(glyphs);
    if (cells <= 0 || box_width <= 0 || box_height <= 0) return out;
    int cell = std::max(1, preferred_cell);
    while (cell > 1 && (cells * cell > box_width || kPixelGlyphHeight * cell > box_height)) --cell;
    if (cells * cell > box_width || kPixelGlyphHeight * cell > box_height) return out;
    out.fits = true;
    out.cell = cell;
    out.width = cells * cell;
    out.height = kPixelGlyphHeight * cell;
    const int left = (box_width - out.width) / 2;
    const int top = (box_height - out.height) / 2;
    int x = left;
    for (const PixelGlyph* g : glyphs) {
        out.glyphs.push_back({g, x, top});
        x += (g->width + kPixelGlyphGap) * cell;
    }
    return out;
}

}  // namespace burndot
