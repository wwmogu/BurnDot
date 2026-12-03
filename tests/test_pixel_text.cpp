// The pixel style's glyph sets (burndot/pixel_font.hpp) and text layout (burndot/pixel_text.hpp).

#include "test_runner.hpp"

#include "burndot/geometry.hpp"
#include "burndot/panel_model.hpp"
#include "burndot/pixel_font.hpp"
#include "burndot/pixel_text.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace {

using burndot::PixelFontId;
using burndot::PixelTextRole;

constexpr PixelFontId kAllFonts[] = {PixelFontId::Micro, PixelFontId::Small, PixelFontId::Medium};
constexpr PixelFontId kTextFonts[] = {PixelFontId::Small, PixelFontId::Medium};
constexpr int kSimSunStrikes[] = {12, 13, 14, 15, 16, 17};

// The symbols outside ASCII that the card prints: ≈ → · … – — × “ ” ‘ ’.
constexpr char32_t kSymbols[] = {U'≈', U'→', U'·', U'…', U'–', U'—', U'×', U'“', U'”', U'‘', U'’'};

// Every character the ball's big value can contain (ui::ball_value_text).
const char32_t kBallCharacters[] = {U'0', U'1', U'2', U'3', U'4', U'5', U'6', U'7', U'8', U'9', U'.',
                                    U'%', U'K', U'M', U'B', U'$', U'≈', U'!', U'–', U'…', U'-'};

// Decodes UTF-8 (the sources are valid UTF-8).
std::u32string decode(std::string_view text) {
    std::u32string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        int extra = lead < 0x80 ? 0 : (lead & 0xE0) == 0xC0 ? 1 : (lead & 0xF0) == 0xE0 ? 2 : 3;
        char32_t cp = extra == 0 ? lead : extra == 1 ? (lead & 0x1Fu) : extra == 2 ? (lead & 0x0Fu) : (lead & 0x07u);
        for (int k = 1; k <= extra && i + static_cast<std::size_t>(k) < text.size(); ++k)
            cp = (cp << 6) | (static_cast<unsigned char>(text[i + static_cast<std::size_t>(k)]) & 0x3Fu);
        out.push_back(cp);
        i += static_cast<std::size_t>(extra) + 1;
    }
    return out;
}

// The characters of every string literal in a source file (escapes other than \" and \\ are skipped).
std::u32string literal_characters(const char* relative) {
    std::ifstream input(std::string(BURNDOT_SOURCE_DIR) + "/" + relative, std::ios::binary);
    const std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    CHECK(!source.empty());
    std::string chars;
    bool in_string = false;
    for (std::size_t i = 0; i < source.size(); ++i) {
        const char c = source[i];
        if (!in_string) {
            if (c == '"' && (i == 0 || source[i - 1] != '\'')) in_string = true;
            // Skip line comments, which may quote characters the tables do not use.
            if (c == '/' && i + 1 < source.size() && source[i + 1] == '/') {
                while (i < source.size() && source[i] != '\n') ++i;
            }
            continue;
        }
        if (c == '\\' && i + 1 < source.size()) {
            const char next = source[++i];
            if (next == '"' || next == '\\') chars += next;
            continue;
        }
        if (c == '"') {
            in_string = false;
            continue;
        }
        chars += c;
    }
    return decode(chars);
}

// The number of cells in which two glyphs differ, on a common grid.
int differing_cells(const burndot::PixelGlyph& a, const burndot::PixelGlyph& b) {
    int count = 0;
    for (int y = 0; y < burndot::kPixelFontMaxRows; ++y)
        for (int x = 0; x < burndot::kPixelGlyphMaxWidth + 1; ++x) count += a.on(x, y) != b.on(x, y) ? 1 : 0;
    return count;
}

// The inked cells of a line laid out at 1 px cells, as a set of (x, y).
std::set<std::pair<int, int>> line_ink(const burndot::PixelLine& line, const burndot::PixelTextStyle& style) {
    std::set<std::pair<int, int>> out;
    for (const auto& piece : line.pieces) {
        if (!piece.glyph) continue;
        for (int y = 0; y < burndot::kPixelFontMaxRows; ++y)
            for (int x = 0; x <= piece.glyph->width; ++x)
                if (burndot::pixel_ink(*piece.glyph, x, y, style.bold)) out.insert({piece.x + x, y});
    }
    return out;
}

int no_cjk(std::u32string_view) { return -1; }

}  // namespace

TEST(pixel_fonts_keep_every_glyph_inside_its_box) {
    for (const PixelFontId id : kAllFonts) {
        const auto& font = burndot::pixel_font(id);
        CHECK(font.id == id);
        CHECK(font.rows <= burndot::kPixelFontMaxRows);
        CHECK(font.cap <= font.ascent && font.ascent <= font.rows);
        std::set<char32_t> chars;
        std::set<std::pair<int, std::array<std::uint16_t, burndot::kPixelFontMaxRows>>> shapes;
        for (const auto& g : font.glyphs) {
            CHECK(g.width >= 1 && g.width <= burndot::kPixelGlyphMaxWidth);
            bool any = false;
            for (std::size_t y = 0; y < g.rows.size(); ++y) {
                CHECK_EQ(g.rows[y] >> g.width, 0);                             // nothing outside the glyph's width
                if (static_cast<int>(y) >= font.rows) CHECK_EQ(g.rows[y], 0);  // nor below the font's box
                if (g.rows[y] != 0) any = true;
            }
            CHECK(any || g.ch == U' ');
            CHECK(!g.on(-1, 0) && !g.on(g.width, 0) && !g.on(0, burndot::kPixelFontMaxRows));
            chars.insert(g.ch);
            shapes.insert({g.width, g.rows});
            CHECK(font.find(g.ch) == &g);
        }
        CHECK_EQ(chars.size(), font.glyphs.size());   // one glyph per character
        CHECK_EQ(shapes.size(), font.glyphs.size());  // and no two alike
    }
}

TEST(pixel_font_capitals_and_digits_stand_on_the_baseline_at_cap_height) {
    for (const PixelFontId id : kAllFonts) {
        const auto& font = burndot::pixel_font(id);
        for (const auto& g : font.glyphs) {
            const bool letter = g.ch >= U'A' && g.ch <= U'Z';
            const bool digit = g.ch >= U'0' && g.ch <= U'9';
            if (!letter && !digit) continue;
            if (g.ch == U'Q') continue;  // its tail may reach below in other sets
            int first = -1, last = -1;
            for (int y = 0; y < font.rows; ++y) {
                if (g.rows[static_cast<std::size_t>(y)] == 0) continue;
                if (first < 0) first = y;
                last = y;
            }
            CHECK_EQ(first, font.ascent - font.cap);
            CHECK_EQ(last, font.ascent - 1);
        }
    }
}

TEST(pixel_font_confusable_characters_differ) {
    for (const PixelFontId id : kTextFonts) {
        const auto& font = burndot::pixel_font(id);
        const auto differ = [&](char32_t a, char32_t b) {
            const auto* ga = font.find(a);
            const auto* gb = font.find(b);
            CHECK(ga && gb);
            return differing_cells(*ga, *gb);
        };
        CHECK(differ(U'0', U'O') >= 2);
        CHECK(differ(U'0', U'8') >= 3);
        CHECK(differ(U'1', U'l') >= 3);
        CHECK(differ(U'1', U'I') >= 3);
        CHECK(differ(U'l', U'I') >= 3);
        CHECK(differ(U'5', U'S') >= 3);
        CHECK(differ(U'8', U'B') >= 3);
        CHECK(differ(U'5', U'6') >= 3);
        CHECK(differ(U'$', U'S') >= 3);
        CHECK(differ(U'2', U'Z') >= 2);
        // "rn" is never drawn like "m".
        for (const bool bold : {false, true}) {
            burndot::PixelTextStyle style;
            style.font = id;
            style.bold = bold;
            const auto rn = burndot::layout_pixel_line(U"rn", style, no_cjk);
            const auto m = burndot::layout_pixel_line(U"m", style, no_cjk);
            CHECK(rn.ok && m.ok);
            CHECK(rn.width != m.width || line_ink(rn, style) != line_ink(m, style));
        }
    }
    const auto& micro = burndot::pixel_font(PixelFontId::Micro);
    CHECK(differing_cells(*micro.find(U'8'), *micro.find(U'B')) >= 2);
    CHECK(differing_cells(*micro.find(U'0'), *micro.find(U'8')) >= 1);
}

TEST(pixel_bold_glyphs_are_one_cell_wider_and_stay_distinct) {
    for (const PixelFontId id : kTextFonts) {
        const auto& font = burndot::pixel_font(id);
        std::set<std::vector<bool>> shapes;
        for (const auto& g : font.glyphs) {
            std::vector<bool> ink;
            for (int y = 0; y < font.rows; ++y) {
                for (int x = 0; x <= g.width; ++x) {
                    const bool bold = burndot::pixel_ink(g, x, y, true);
                    if (g.on(x, y)) CHECK(bold);  // bold covers the regular glyph
                    ink.push_back(bold);
                }
                CHECK(!burndot::pixel_ink(g, g.width + 1, y, true));
            }
            ink.push_back(g.width % 2 == 1);  // keep widths apart in the set
            ink.push_back(g.width > 3);
            shapes.insert(ink);
        }
        // Bold may merge a few dotted punctuation marks, never letters or digits.
        const auto bold_differ = [&](char32_t a, char32_t b) {
            const auto* ga = font.find(a);
            const auto* gb = font.find(b);
            int count = 0;
            for (int y = 0; y < font.rows; ++y)
                for (int x = 0; x <= burndot::kPixelGlyphMaxWidth; ++x)
                    count += burndot::pixel_ink(*ga, x, y, true) != burndot::pixel_ink(*gb, x, y, true) ? 1 : 0;
            return count;
        };
        CHECK(bold_differ(U'0', U'O') >= 1);
        CHECK(bold_differ(U'0', U'8') >= 2);
        CHECK(bold_differ(U'5', U'S') >= 2);
        CHECK(bold_differ(U'8', U'B') >= 2);
        CHECK(bold_differ(U'1', U'l') >= 2);
        CHECK(shapes.size() + 8 >= font.glyphs.size());
        // A bold line is one cell wider per glyph.
        burndot::PixelTextStyle regular;
        regular.font = id;
        burndot::PixelTextStyle bold = regular;
        bold.bold = true;
        const auto a = burndot::layout_pixel_line(U"Today", regular, no_cjk);
        const auto b = burndot::layout_pixel_line(U"Today", bold, no_cjk);
        CHECK_EQ(b.width, a.width + 5);
    }
}

TEST(pixel_fonts_cover_the_string_tables_and_formatted_numbers) {
    // Every character of both string tables is either in both text sets or drawn from the Chinese strike;
    // none of them makes a string fall back to the smooth font.
    std::set<char32_t> outside;
    for (const char* file : {"src/i18n.cpp", "ui/ui_strings.hpp"}) {
        for (const char32_t ch : literal_characters(file)) {
            if (ch < 0x20) continue;  // \n and the like
            const bool in_sets =
                burndot::pixel_font(PixelFontId::Small).find(ch) && burndot::pixel_font(PixelFontId::Medium).find(ch);
            if (ch < 0x7F) CHECK(in_sets);
            if (!in_sets && !burndot::pixel_cjk_char(ch)) outside.insert(ch);
        }
    }
    for (const char32_t ch : outside) std::fprintf(stderr, "  not drawable as pixel text: U+%04X\n", unsigned(ch));
    CHECK(outside.empty());
    // All of printable ASCII and the symbols.
    for (const PixelFontId id : kTextFonts) {
        const auto& font = burndot::pixel_font(id);
        for (char32_t ch = 0x20; ch < 0x7F; ++ch) CHECK(font.find(ch) != nullptr);
        for (const char32_t ch : kSymbols) CHECK(font.find(ch) != nullptr);
        CHECK(font.find(U'¥') == nullptr);  // ¥ is not drawn from the set
    }
    // Numbers, dates, costs and percents as the card and the ball format them.
    std::vector<std::string> samples = {"$33.88", "$0.0042", "$1.2K", "$-1.00", "39,390,000",       "2026-11-30",
                                        "<1%",    "100%",    "52%",   "12",     "\xE2\x89\x88$2.86"};
    for (const std::int64_t n : {0LL, 7LL, 999LL, 1000LL, 1500LL, 99'949LL, 640'000LL, 2'600'000LL, 16'200'000LL,
                                 999'999'999LL, 1'000'000'000LL, 123'456'789'012LL, -1'500LL}) {
        samples.push_back(burndot::compact_count(n));
        samples.push_back(burndot::token_share_text(n, 2'000'000'000LL));
    }
    for (const auto& sample : samples) {
        for (const PixelFontId id : kTextFonts) {
            burndot::PixelTextStyle style;
            style.font = id;
            CHECK(burndot::layout_pixel_line(decode(sample), style, no_cjk).ok);
        }
    }
    // The ball's value characters are in every set, Micro included.
    for (const PixelFontId id : kAllFonts)
        for (const char32_t ch : kBallCharacters) CHECK(burndot::pixel_font(id).find(ch) != nullptr);
}

TEST(pixel_text_style_per_role_and_scale) {
    // The table in docs/skins.md: [role][scale] -> set, cell, Chinese strike x multiplier; English, then Chinese.
    struct Row {
        PixelTextRole role;
        float scale;
        bool zh;
        PixelFontId font;
        int cell;
        int ppem;
        int k;
    };
    using enum PixelTextRole;
    constexpr auto S = PixelFontId::Small, M = PixelFontId::Medium;
    const Row rows[] = {
        {Body, 1.0f, false, M, 1, 12, 1},    {Body, 1.25f, false, M, 1, 12, 1},   {Body, 1.5f, false, S, 2, 17, 1},
        {Body, 1.75f, false, S, 2, 17, 1},   {Body, 2.0f, false, M, 2, 12, 2},    {Detail, 1.0f, false, S, 1, 12, 1},
        {Detail, 1.0f, true, M, 1, 12, 1},   {Detail, 1.25f, false, M, 1, 12, 1}, {Detail, 1.5f, false, M, 1, 12, 1},
        {Detail, 1.75f, false, S, 2, 17, 1}, {Detail, 2.0f, false, S, 2, 17, 1},  {Tag, 1.0f, false, S, 1, 12, 1},
        {Tag, 1.0f, true, M, 1, 12, 1},      {Tag, 1.5f, false, M, 1, 12, 1},     {Tag, 2.0f, false, S, 2, 17, 1},
        {Title, 1.0f, false, M, 1, 12, 1},   {Title, 1.25f, false, S, 2, 17, 1},  {Title, 2.0f, false, S, 3, 14, 2},
        {Hero, 1.0f, false, S, 3, 14, 2},    {Hero, 1.5f, false, S, 4, 12, 3},    {Hero, 2.0f, false, S, 6, 14, 4},
    };
    for (const Row& row : rows) {
        const auto style = burndot::pixel_text_style(row.role, row.scale, row.zh, kSimSunStrikes);
        CHECK(style.font == row.font);
        CHECK_EQ(style.cell, row.cell);
        CHECK_EQ(style.cjk_ppem, row.ppem);
        CHECK_EQ(style.cjk_scale, row.k);
    }
    // Bold only at 1 px cells, for the semibold roles.
    CHECK(burndot::pixel_text_style(Strong, 1.0f, false, kSimSunStrikes).bold);
    CHECK(burndot::pixel_text_style(Strong, 1.0f, false, kSimSunStrikes).cjk_bold);
    CHECK(!burndot::pixel_text_style(Body, 1.0f, false, kSimSunStrikes).bold);
    CHECK(!burndot::pixel_text_style(Strong, 2.0f, false, kSimSunStrikes).bold);
    CHECK(!burndot::pixel_text_style(Strong, 2.0f, false, kSimSunStrikes).cjk_bold);
    // Without strikes there is no Chinese, and the Latin choice does not change.
    const auto bare = burndot::pixel_text_style(Body, 1.0f, true, {});
    CHECK_EQ(bare.cjk_ppem, 0);
    CHECK(bare.font == M);
    CHECK(burndot::pixel_text_style(Detail, 1.0f, true, {}).font == S);
    // Never far above the smooth capitals, at any scale from 100% to 300%.
    for (const PixelTextRole role : {Hero, Title, Body, Strong, Detail, Tag}) {
        for (int percent = 100; percent <= 300; percent += 25) {
            const float scale = static_cast<float>(percent) / 100.f;
            const auto style = burndot::pixel_text_style(role, scale, false, kSimSunStrikes);
            const float target = burndot::pixel_role_size(role) * burndot::kSmoothCapHeight * scale;
            CHECK(static_cast<float>(style.cap_px()) <= target * 1.35f);
            CHECK(static_cast<float>(style.cap_px()) >= target * 0.6f);
        }
    }
    // The smooth formats map to their roles.
    CHECK(burndot::pixel_text_role(29, true) == Hero);
    CHECK(burndot::pixel_text_role(15, true) == Title);
    CHECK(burndot::pixel_text_role(13, false) == Body);
    CHECK(burndot::pixel_text_role(13, true) == Strong);
    CHECK(burndot::pixel_text_role(11, false) == Detail);
    CHECK(burndot::pixel_text_role(10, false) == Tag);
}

TEST(pixel_line_layout_sets_glyphs_a_cell_apart_and_measures_chinese_runs) {
    burndot::PixelTextStyle style;
    style.font = PixelFontId::Medium;
    style.cell = 2;
    style.cjk_ppem = 12;
    style.cjk_scale = 2;
    std::vector<std::u32string> runs;
    const auto advance = [&](std::u32string_view run) {
        runs.emplace_back(run);
        return 12 * static_cast<int>(run.size());
    };
    // "1" (5 cells), "令牌" (24 px at 1x), " ", "x" (5 cells).
    const auto line = burndot::layout_pixel_line(U"1令牌 x", style, advance);
    CHECK(line.ok);
    CHECK_EQ(line.pieces.size(), 4u);
    CHECK_EQ(runs.size(), 1u);
    CHECK(runs[0] == U"令牌");
    CHECK_EQ(line.pieces[0].x, 0);
    CHECK_EQ(line.pieces[0].width, 10);
    CHECK_EQ(line.pieces[1].x, 12);  // a cell after the glyph
    CHECK_EQ(line.pieces[1].width, 48);
    CHECK(line.pieces[1].cjk == U"令牌");
    CHECK_EQ(line.pieces[2].x, 60);  // the run's advance includes its own spacing
    CHECK_EQ(line.pieces[3].x, 60 + 6 + 2);
    CHECK_EQ(line.width, 60 + 6 + 2 + 10);
    // Nothing is dropped: every character is in a piece, in order.
    std::u32string again;
    for (const auto& piece : line.pieces) again += piece.glyph ? std::u32string(1, piece.glyph->ch) : piece.cjk;
    CHECK(again == U"1令牌 x");
    // The empty string is an empty line.
    const auto empty = burndot::layout_pixel_line(U"", style, advance);
    CHECK(empty.ok);
    CHECK_EQ(empty.width, 0);
}

TEST(pixel_line_layout_falls_back_without_dropping_characters) {
    burndot::PixelTextStyle style;
    style.cjk_ppem = 12;
    const auto all = [](std::u32string_view run) { return 12 * static_cast<int>(run.size()); };
    // Characters neither set nor the Chinese font draws: the whole string goes to the smooth path.
    for (const std::u32string& text :
         {std::u32string(U"café"), std::u32string(U"model \U0001F600"), std::u32string(U"¥1,000"), std::u32string(U"Ж"),
          std::u32string(1, char32_t(0xD800)), std::u32string(1, char32_t(0x110000))}) {
        const auto line = burndot::layout_pixel_line(text, style, all);
        CHECK(!line.ok);
        CHECK(line.pieces.empty());
    }
    // Chinese without a strike, or a run the font cannot draw.
    burndot::PixelTextStyle no_strike;
    CHECK(!burndot::layout_pixel_line(U"令", no_strike, all).ok);
    CHECK(!burndot::layout_pixel_line(U"令", style, no_cjk).ok);
    CHECK(!burndot::layout_pixel_line(U"令", style, {}).ok);
    // Latin alone needs no Chinese font.
    CHECK(burndot::layout_pixel_line(U"Codex 9.8M", no_strike, {}).ok);
}

TEST(pixel_ball_value_takes_the_largest_set_that_fits) {
    // 2.6M: 5 + 1 + 5 + 5 cells and three gaps = 19 cells; 38 px at 2 px in a 46 x 16 box.
    auto fit = burndot::fit_pixel_value(U"2.6M", 46, 16, 2, 5);
    CHECK(fit.ok);
    CHECK(fit.style.font == PixelFontId::Small);
    CHECK_EQ(fit.style.cell, 2);
    CHECK_EQ(fit.line.width, 38);
    CHECK_EQ(fit.left, 4);
    CHECK_EQ(fit.top, 1);
    CHECK_EQ(fit.line.pieces[1].x, 12);
    // ≈$2.86 is 31 cells in Small (62 px): the 3 x 5 set at 2 px (22 cells, 44 px) comes before Small at 1 px.
    fit = burndot::fit_pixel_value(U"≈$2.86", 46, 16, 2, 5);
    CHECK(fit.ok);
    CHECK(fit.style.font == PixelFontId::Micro);
    CHECK_EQ(fit.style.cell, 2);
    CHECK_EQ(fit.line.width, 44);
    CHECK_EQ(fit.top, 1);  // '$' reaches a cell above the capitals, which are centred
    // At 150% (69 x 24, cells up to 3) Small fits at 2 px.
    fit = burndot::fit_pixel_value(U"≈$2.86", 69, 24, 3, 7);
    CHECK(fit.style.font == PixelFontId::Small);
    CHECK_EQ(fit.style.cell, 2);
    // At 150% nothing with capitals of 8 px fits a long value; Small at 1 px still draws it in pixels.
    fit = burndot::fit_pixel_value(U"≈$100000B", 69, 24, 3, 8);
    CHECK(fit.ok);
    CHECK(fit.style.font == PixelFontId::Small);
    CHECK_EQ(fit.style.cell, 1);
    // Nothing fits above the smallest capitals allowed: the smooth path draws it.
    CHECK(!burndot::fit_pixel_value(U"≈$100000000B", 46, 16, 2, 5).ok);
    CHECK(!burndot::fit_pixel_value(U"1", 0, 16, 2, 5).ok);
    CHECK(!burndot::fit_pixel_value(U"", 46, 16, 2, 5).ok);
    // The height limits the set and the cell too: Small at 2 px is 14 px tall.
    fit = burndot::fit_pixel_value(U"!", 46, 10, 2, 5);
    CHECK(fit.ok);
    CHECK(fit.style.font == PixelFontId::Micro);
    CHECK_EQ(fit.style.cell, 2);
    fit = burndot::fit_pixel_value(U"!", 46, 8, 2, 5);
    CHECK(fit.style.font == PixelFontId::Small);
    CHECK_EQ(fit.style.cell, 1);
}
