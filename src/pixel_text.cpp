#include "burndot/pixel_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace burndot {
namespace {

struct RoleSpec {
    PixelTextRole role;
    float size;
    bool bold;
};

constexpr RoleSpec kRoles[] = {
    {PixelTextRole::Hero, 29, true},   {PixelTextRole::Title, 15, true},   {PixelTextRole::Body, 13, false},
    {PixelTextRole::Strong, 13, true}, {PixelTextRole::Detail, 11, false}, {PixelTextRole::Tag, 10, false},
};

const RoleSpec& spec(PixelTextRole role) {
    for (const auto& item : kRoles)
        if (item.role == role) return item;
    return kRoles[2];
}

constexpr PixelFontId kTextFonts[] = {PixelFontId::Small, PixelFontId::Medium};
constexpr int kMaxCell = 16;
constexpr int kMaxCjkScale = 8;

}  // namespace

PixelTextRole pixel_text_role(float size_dip, bool semibold) {
    const RoleSpec* best = nullptr;
    for (const auto& item : kRoles) {
        if (item.bold != semibold) continue;
        if (!best || std::fabs(item.size - size_dip) < std::fabs(best->size - size_dip)) best = &item;
    }
    return best ? best->role : PixelTextRole::Body;
}

float pixel_role_size(PixelTextRole role) { return spec(role).size; }
bool pixel_role_bold(PixelTextRole role) { return spec(role).bold; }

int PixelTextStyle::cap_px() const { return pixel_font(font).cap * cell; }

PixelTextStyle pixel_text_style(PixelTextRole role, float scale, bool cjk_context, std::span<const int> strikes) {
    const RoleSpec& s = spec(role);
    const float target = s.size * kSmoothCapHeight * std::max(scale, 0.1f);
    int min_cap = 1;
    if (cjk_context && !strikes.empty()) {
        const int smallest = *std::min_element(strikes.begin(), strikes.end());
        min_cap = (smallest * kCjkPerCapDen + kCjkPerCapNum - 1) / kCjkPerCapNum;
    }
    // Every (set, cell) by capital height, smaller first; Small before Medium at the same height.
    struct Candidate {
        PixelFontId font;
        int cell;
        int cap;
    };
    std::vector<Candidate> all;
    for (const PixelFontId font : kTextFonts)
        for (int cell = 1; cell <= kMaxCell; ++cell) all.push_back({font, cell, pixel_font(font).cap * cell});
    std::stable_sort(all.begin(), all.end(), [](const Candidate& a, const Candidate& b) { return a.cap < b.cap; });
    std::erase_if(all, [&](const Candidate& c) { return c.cap < min_cap; });
    // The largest not above 105% of the target; if that is under 75% of it (or there is none), the next one up.
    std::size_t pick = 0;
    bool found = false;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (static_cast<float>(all[i].cap) <= target * 1.05f) {
            pick = i;
            found = true;
        }
    }
    if (!found) {
        pick = 0;
    } else if (static_cast<float>(all[pick].cap) < target * 0.75f && pick + 1 < all.size()) {
        ++pick;
    }
    PixelTextStyle out;
    out.font = all[pick].font;
    out.cell = all[pick].cell;
    out.bold = s.bold && out.cell == 1;
    // The Chinese strike nearest kCjkPerCap times the capital height; a tie takes the smaller.
    const int cap = all[pick].cap;
    const int want_num = cap * kCjkPerCapNum;  // the wanted size times kCjkPerCapDen
    int best_size = 0;
    for (const int strike : strikes) {
        if (strike <= 0) continue;
        for (int k = 1; k <= kMaxCjkScale; ++k) {
            const int size = strike * k;
            if (best_size == 0) {
                best_size = size;
                out.cjk_ppem = strike;
                out.cjk_scale = k;
                continue;
            }
            const int d = std::abs(size * kCjkPerCapDen - want_num);
            const int best_d = std::abs(best_size * kCjkPerCapDen - want_num);
            if (d < best_d || (d == best_d && size < best_size)) {
                best_size = size;
                out.cjk_ppem = strike;
                out.cjk_scale = k;
            }
        }
    }
    out.cjk_bold = s.bold && out.cjk_scale == 1 && out.cjk_ppem > 0;
    return out;
}

bool pixel_cjk_char(char32_t ch) {
    return (ch >= 0x2E80 && ch <= 0x2FDF) ||  // CJK radicals, Kangxi radicals
           (ch >= 0x3000 && ch <= 0x30FF) ||  // CJK symbols and punctuation, hiragana, katakana
           (ch >= 0x3100 && ch <= 0x31FF) ||  // bopomofo, Hangul compatibility jamo, kanbun, strokes
           (ch >= 0x3200 && ch <= 0x4DBF) ||  // enclosed CJK, compatibility, extension A
           (ch >= 0x4E00 && ch <= 0x9FFF) ||  // CJK unified ideographs
           (ch >= 0xF900 && ch <= 0xFAFF) ||  // compatibility ideographs
           (ch >= 0xFE30 && ch <= 0xFE4F) ||  // CJK compatibility forms
           (ch >= 0xFF00 && ch <= 0xFFEF);    // half-width and full-width forms
}

PixelLine layout_pixel_line(std::u32string_view text, const PixelTextStyle& style, const CjkAdvance& cjk_advance) {
    PixelLine out;
    const PixelFont& font = pixel_font(style.font);
    const int cell = std::max(1, style.cell);
    const int gap = kPixelGlyphGap * cell;
    int x = 0;
    bool after_glyph = false;  // a built-in glyph's trailing gap is due before the next piece
    for (std::size_t i = 0; i < text.size();) {
        const char32_t ch = text[i];
        if (ch > 0x10FFFF || (ch >= 0xD800 && ch <= 0xDFFF)) return {};
        if (const PixelGlyph* glyph = font.find(ch)) {
            if (after_glyph) x += gap;
            const int width = glyph->width * cell + (style.bold ? 1 : 0);
            out.pieces.push_back({glyph, {}, x, width});
            x += width;
            after_glyph = true;
            ++i;
            continue;
        }
        if (!pixel_cjk_char(ch) || style.cjk_ppem <= 0 || !cjk_advance) return {};
        std::size_t end = i;
        while (end < text.size() && pixel_cjk_char(text[end]) && !font.find(text[end])) ++end;
        const std::u32string_view run = text.substr(i, end - i);
        const int advance = cjk_advance(run);
        if (advance < 0) return {};
        if (after_glyph) x += gap;
        const int width = advance * std::max(1, style.cjk_scale) + (style.cjk_bold ? 1 : 0);
        out.pieces.push_back({nullptr, std::u32string(run), x, width});
        x += width;
        after_glyph = false;
        i = end;
    }
    out.ok = true;
    out.width = x;
    return out;
}

PixelValueFit fit_pixel_value(std::u32string_view text, int box_width, int box_height, int max_cell, int min_cap_px) {
    struct Candidate {
        PixelFontId font;
        int cell;
        int cap;
    };
    std::vector<Candidate> all;
    for (int cell = std::max(1, max_cell); cell >= 1; --cell)
        for (const PixelFontId font : {PixelFontId::Small, PixelFontId::Micro})
            all.push_back({font, cell, pixel_font(font).cap * cell});
    // Larger capitals first, where Small counts a quarter more: its 5 x 7 glyphs read better than 3 x 5 ones
    // of about the same height.
    const auto weight = [](const Candidate& c) { return c.cap * (c.font == PixelFontId::Small ? 5 : 4); };
    std::stable_sort(all.begin(), all.end(),
                     [&](const Candidate& a, const Candidate& b) { return weight(a) > weight(b); });
    // Small at one pixel per cell is the glyphs as drawn, readable at any scale: it is the last choice
    // when nothing with large enough capitals fits.
    if (max_cell > 1 && min_cap_px > pixel_font(PixelFontId::Small).cap) all.push_back({PixelFontId::Small, 1, 0});
    for (const Candidate& c : all) {
        if (c.cap < min_cap_px && c.cap != 0) continue;
        PixelTextStyle style;
        style.font = c.font;
        style.cell = c.cell;
        PixelLine line = layout_pixel_line(text, style, {});
        if (!line.ok || line.pieces.empty() || line.width > box_width) continue;
        // The rows the glyphs use, so that '$' above and below the capitals still fits.
        const PixelFont& font = pixel_font(c.font);
        int first = font.rows, last = -1;
        for (const auto& piece : line.pieces) {
            for (int y = 0; y < font.rows; ++y) {
                if (piece.glyph->rows[static_cast<std::size_t>(y)] == 0) continue;
                first = std::min(first, y);
                last = std::max(last, y);
            }
        }
        if (last < 0) {
            first = font.ascent - font.cap;
            last = font.ascent - 1;
        }
        // The capitals centred; an odd pixel left over goes below.
        const int cap = font.cap * c.cell;
        const int top = (box_height - cap) / 2 - (font.ascent - font.cap) * c.cell;
        if (top + first * c.cell < 0 || top + (last + 1) * c.cell > box_height) continue;
        PixelValueFit fit;
        fit.ok = true;
        fit.style = style;
        fit.left = (box_width - line.width) / 2;
        fit.top = top;
        fit.line = std::move(line);
        return fit;
    }
    return {};
}

}  // namespace burndot
