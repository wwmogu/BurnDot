#include "pixel_text.hpp"
#include "pixel_paint.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ui {
namespace {

constexpr int kMaxBitmapWidth = 4096;

// UTF-16 to code points; nullopt for an unpaired surrogate.
std::optional<std::u32string> code_points(std::wstring_view text) {
    std::u32string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto unit = static_cast<char32_t>(text[i]);
        if (unit >= 0xD800 && unit <= 0xDBFF) {
            if (i + 1 >= text.size()) return std::nullopt;
            const auto low = static_cast<char32_t>(text[i + 1]);
            if (low < 0xDC00 || low > 0xDFFF) return std::nullopt;
            out.push_back(0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00));
            ++i;
        } else if (unit >= 0xDC00 && unit <= 0xDFFF) {
            return std::nullopt;
        } else {
            out.push_back(unit);
        }
    }
    return out;
}

// Fills the runs of lit cells of one row: `lit(x)` for x in [0, width), each cell `w` x `h` device pixels
// with cell (0, row) at (left, top). Grows `ink` by what it fills.
template <class Lit>
void fill_row(ID2D1RenderTarget& rt, ID2D1Brush* brush, int width, int left, int top, int w, int h, float scale,
              PixelText::Box& ink, Lit&& lit) {
    for (int x = 0; x < width;) {
        if (!lit(x)) {
            ++x;
            continue;
        }
        int end = x;
        while (end < width && lit(end)) ++end;
        const int x0 = left + x * w, x1 = left + end * w;
        pixel::fill_px(rt, brush, x0, top, x1 - x0, h, scale);
        if (ink.x1 <= ink.x0) {
            ink = {x0, top, x1, top + h};
        } else {
            ink = {std::min(ink.x0, x0), std::min(ink.y0, top), std::max(ink.x1, x1), std::max(ink.y1, top + h)};
        }
        x = end;
    }
}

}  // namespace

void PixelText::release() {
    runs_.clear();
    // GDI does not delete an object that is selected into a DC: put the DC's own font and bitmap back and
    // delete the DC before the fonts and the bitmap.
    if (dc_ && old_font_) SelectObject(dc_, old_font_);
    if (dc_ && old_bitmap_) SelectObject(dc_, old_bitmap_);
    if (dc_) DeleteDC(dc_);
    for (auto& [size, item] : fonts_)
        if (item.font) DeleteObject(item.font);
    fonts_.clear();
    if (bitmap_) DeleteObject(bitmap_);
    dc_ = nullptr;
    bitmap_ = nullptr;
    old_bitmap_ = nullptr;
    old_font_ = nullptr;
    bits_ = nullptr;
    bits_width_ = bits_height_ = 0;
    strikes_.clear();
    probed_ = false;
}

// Frees what the probe made and remembers that it failed, so that ready() stays false until release().
bool PixelText::give_up() {
    release();
    probed_ = true;
    return false;
}

bool PixelText::ready() {
    if (probed_) return dc_ != nullptr;
    probed_ = true;
    dc_ = CreateCompatibleDC(nullptr);
    if (!dc_) return false;
    // SimSun itself, not a substitute the font mapper picked, and the sizes its EBLC table has bitmaps for.
    if (!strike(12)) return give_up();
    wchar_t face[LF_FACESIZE] = {};
    GetTextFaceW(dc_, LF_FACESIZE, face);
    const std::wstring_view got(face);
    if (got != face_ && !(face_ == L"SimSun" && got == L"\x5B8B\x4F53")) return give_up();
    const DWORD tag = 'E' | ('B' << 8) | ('L' << 16) | (static_cast<DWORD>('C') << 24);
    const DWORD size = GetFontData(dc_, tag, 0, nullptr, 0);
    if (size == GDI_ERROR || size < 8) return give_up();
    std::vector<std::uint8_t> table(size);
    if (GetFontData(dc_, tag, 0, table.data(), size) != size) return give_up();
    const auto u32 = [&](std::size_t at) {
        return (static_cast<std::uint32_t>(table[at]) << 24) | (static_cast<std::uint32_t>(table[at + 1]) << 16) |
               (static_cast<std::uint32_t>(table[at + 2]) << 8) | table[at + 3];
    };
    // EBLC: version, numSizes, then numSizes BitmapSize records of 48 bytes; ppemY is byte 45 of a record
    // and bitDepth byte 46. Only one-bit strikes are dot-matrix.
    const std::uint32_t count = u32(4);
    for (std::uint32_t i = 0; i < count && 8 + (i + 1) * 48 <= size; ++i) {
        const std::size_t record = 8 + i * 48;
        const int ppem = table[record + 45];
        if (table[record + 46] == 1 && ppem > 0) strikes_.push_back(ppem);
    }
    if (strikes_.empty()) return give_up();
    std::sort(strikes_.begin(), strikes_.end());
    strikes_.erase(std::unique(strikes_.begin(), strikes_.end()), strikes_.end());
    return true;
}

std::span<const int> PixelText::strikes() {
    ready();
    return strikes_;
}

const PixelText::Strike* PixelText::strike(int ppem) {
    if (!dc_) return nullptr;
    const auto found = fonts_.find(ppem);
    if (found != fonts_.end()) {
        SelectObject(dc_, found->second.font);
        return &found->second;
    }
    HFONT font = CreateFontW(-ppem, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, GB2312_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, FF_DONTCARE, face_.c_str());
    if (!font) return nullptr;
    const HGDIOBJ previous = SelectObject(dc_, font);
    if (!old_font_) old_font_ = previous;
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc_, &metrics);
    Strike made{font, static_cast<int>(metrics.tmAscent), static_cast<int>(metrics.tmDescent)};
    return &fonts_.emplace(ppem, made).first->second;
}

const PixelText::Mask* PixelText::mask(std::u32string_view run, int ppem) {
    if (!ready() || run.empty()) return nullptr;
    const auto key = std::make_pair(std::u32string(run), ppem);
    if (const auto found = runs_.find(key); found != runs_.end()) return found->second ? &*found->second : nullptr;
    if (runs_.size() >= kMaxRuns) runs_.clear();
    auto& slot = runs_[key];
    const Strike* font = strike(ppem);
    std::wstring wide;
    for (const char32_t ch : run) {
        if (ch > 0xFFFF) return nullptr;  // the Chinese ranges are all in the basic plane
        wide.push_back(static_cast<wchar_t>(ch));
    }
    if (!font) return nullptr;
    const int length = static_cast<int>(wide.size());
    std::vector<WORD> glyphs(wide.size());
    if (GetGlyphIndicesW(dc_, wide.c_str(), length, glyphs.data(), GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR)
        return nullptr;
    for (const WORD glyph : glyphs)
        if (glyph == 0xFFFF) return nullptr;
    SIZE extent{};
    if (!GetTextExtentPoint32W(dc_, wide.c_str(), length, &extent)) return nullptr;
    const int width = static_cast<int>(extent.cx), height = font->ascent + font->descent;
    if (width <= 0 || height <= 0 || width > kMaxBitmapWidth) return nullptr;
    if (width > bits_width_ || height > bits_height_) {
        if (old_bitmap_) SelectObject(dc_, old_bitmap_);
        if (bitmap_) DeleteObject(bitmap_);
        old_bitmap_ = nullptr;
        bits_ = nullptr;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = std::max(width, bits_width_);
        info.bmiHeader.biHeight = -std::max(height, bits_height_);
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bitmap_) {
            bits_width_ = bits_height_ = 0;
            return nullptr;
        }
        old_bitmap_ = SelectObject(dc_, bitmap_);
        bits_ = static_cast<std::uint32_t*>(bits);
        bits_width_ = static_cast<int>(info.bmiHeader.biWidth);
        bits_height_ = -static_cast<int>(info.bmiHeader.biHeight);
    }
    std::memset(bits_, 0, static_cast<std::size_t>(bits_width_) * static_cast<std::size_t>(bits_height_) * 4);
    SetBkMode(dc_, TRANSPARENT);
    SetTextColor(dc_, RGB(255, 255, 255));
    SetTextAlign(dc_, TA_LEFT | TA_TOP | TA_NOUPDATECP);
    if (!TextOutW(dc_, 0, 0, wide.c_str(), length)) return nullptr;
    GdiFlush();
    Mask out;
    out.width = width;
    out.height = height;
    out.ascent = font->ascent;
    out.on.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            out.on[static_cast<std::size_t>(y * width + x)] =
                (bits_[static_cast<std::size_t>(y) * static_cast<std::size_t>(bits_width_) +
                       static_cast<std::size_t>(x)] &
                 0xFF00u) > 0x7F00u
                    ? 1
                    : 0;
    slot = std::move(out);
    return &*slot;
}

std::optional<PixelText::Line> PixelText::finish(std::u32string_view text, const burndot::PixelTextStyle& style) {
    const auto advance = [this, &style](std::u32string_view run) {
        const Mask* m = mask(run, style.cjk_ppem);
        return m ? m->width : -1;
    };
    Line out;
    out.style = style;
    out.line = burndot::layout_pixel_line(text, style, advance);
    if (!out.line.ok) return std::nullopt;
    const auto& font = burndot::pixel_font(style.font);
    out.cap = font.cap * style.cell;
    out.ascent = font.ascent * style.cell;
    out.descent = font.descent() * style.cell;
    for (const auto& piece : out.line.pieces) {
        if (piece.glyph) continue;
        if (const Strike* s = strike(style.cjk_ppem)) {
            out.ascent = std::max(out.ascent, s->ascent * style.cjk_scale);
            out.descent = std::max(out.descent, s->descent * style.cjk_scale);
        }
        break;
    }
    return out;
}

std::optional<PixelText::Line> PixelText::prepare(std::wstring_view text, burndot::PixelTextRole role, float scale,
                                                  bool chinese) {
    const auto points = code_points(text);
    if (!points) return std::nullopt;
    return finish(*points, burndot::pixel_text_style(role, scale, chinese, strikes()));
}

std::optional<PixelText::Line> PixelText::prepare(std::wstring_view text, const burndot::PixelTextStyle& style) {
    const auto points = code_points(text);
    if (!points) return std::nullopt;
    return finish(*points, style);
}

PixelText::Box PixelText::draw(ID2D1RenderTarget& rt, ID2D1Brush* brush, const Line& line, int left, int baseline,
                               float scale) {
    Box ink;
    if (!brush || !line.line.ok) return ink;
    const pixel::Aliased aliased(rt);
    const auto& style = line.style;
    const auto& font = burndot::pixel_font(style.font);
    const int cell = std::max(1, style.cell);
    const int top = baseline - font.ascent * cell;
    for (const auto& piece : line.line.pieces) {
        const int x0 = left + piece.x;
        if (piece.glyph) {
            const auto& glyph = *piece.glyph;
            const int width = glyph.width + (style.bold ? 1 : 0);
            for (int y = 0; y < font.rows; ++y)
                fill_row(rt, brush, width, x0, top + y * cell, cell, cell, scale, ink,
                         [&](int x) { return burndot::pixel_ink(glyph, x, y, style.bold); });
            continue;
        }
        const Mask* m = mask(piece.cjk, style.cjk_ppem);
        if (!m) continue;
        const int k = std::max(1, style.cjk_scale);
        const int width = m->width + (style.cjk_bold ? 1 : 0);
        const int mask_top = baseline - m->ascent * k;
        for (int y = 0; y < m->height; ++y)
            fill_row(rt, brush, width, x0, mask_top + y * k, k, k, scale, ink,
                     [&](int x) { return m->at(x, y) || (style.cjk_bold && m->at(x - 1, y)); });
    }
    return ink;
}

burndot::PixelTextRole PixelText::role_of(IDWriteTextFormat* font) {
    return burndot::pixel_text_role(font->GetFontSize(), font->GetFontWeight() >= DWRITE_FONT_WEIGHT_SEMI_BOLD);
}

std::optional<float> PixelText::width(ID2D1RenderTarget& rt, IDWriteTextFormat* font, std::wstring_view text,
                                      bool chinese) {
    if (!font) return std::nullopt;
    if (text.empty()) return 0.f;
    const float scale = pixel::scale_of(rt);
    const auto line = prepare(text, role_of(font), scale, chinese);
    if (!line) return std::nullopt;
    return static_cast<float>(line->line.width) / scale;
}

bool PixelText::draw_in(ID2D1RenderTarget& rt, ID2D1Brush* brush, std::wstring_view text, IDWriteTextFormat* font,
                        D2D1_RECT_F rect, bool chinese) {
    if (!font) return false;
    if (text.empty()) return true;
    const float scale = pixel::scale_of(rt);
    const auto line = prepare(text, role_of(font), scale, chinese);
    if (!line) return false;
    const auto box = pixel::snap(rect, scale);
    int left = box.x0;
    switch (font->GetTextAlignment()) {
        case DWRITE_TEXT_ALIGNMENT_TRAILING:
            left = box.x1 - line->line.width;
            break;
        case DWRITE_TEXT_ALIGNMENT_CENTER:
            left = (box.x0 + box.x1 - line->line.width) / 2;
            break;
        default:
            break;
    }
    // Where the smooth font puts the middle of its capitals: a line box centred in the rectangle puts them
    // 0.065 em below its middle; at the top, 0.73 em below the top (Segoe UI's ascent less half its cap height).
    const float size = font->GetFontSize();
    const float middle = font->GetParagraphAlignment() == DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                             ? (rect.top + rect.bottom) / 2 + 0.065f * size
                             : rect.top + 0.73f * size;
    const int cap_top = static_cast<int>(std::lround(middle * scale - static_cast<float>(line->cap) / 2));
    // A Chinese strike reaches further above and below the baseline than the capitals: move the line, by
    // as little as needed, so that its whole height stays in the rectangle where the rectangle has room.
    int baseline = cap_top + line->cap;
    const int below = baseline + line->descent - box.y1;
    if (below > 0) baseline -= std::min(below, std::max(0, baseline - line->ascent - box.y0));
    const int above = box.y0 - (baseline - line->ascent);
    if (above > 0) baseline += std::min(above, std::max(0, box.y1 - baseline - line->descent));
    rt.PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_ALIASED);
    const Box ink = draw(rt, brush, *line, left, baseline, scale);
    rt.PopAxisAlignedClip();
    if (audit) {
        Drawn drawn{std::wstring(text), ink, {box.x0, box.y0, box.x1, box.y1}, 0};
        ID2D1SolidColorBrush* solid = nullptr;
        if (SUCCEEDED(brush->QueryInterface(__uuidof(ID2D1SolidColorBrush), reinterpret_cast<void**>(&solid)))) {
            const auto c = solid->GetColor();
            drawn.rgb = (static_cast<unsigned>(std::lround(c.r * 255)) << 16) |
                        (static_cast<unsigned>(std::lround(c.g * 255)) << 8) |
                        static_cast<unsigned>(std::lround(c.b * 255));
            solid->Release();
        }
        audit->push_back(std::move(drawn));
    }
    return true;
}

}  // namespace ui
