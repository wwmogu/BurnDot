#include "test_runner.hpp"

#include "burndot/geometry.hpp"
#include "burndot/pixel_font.hpp"
#include "burndot/pixel_shapes.hpp"
#include "burndot/skin.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

// Every character the ball's big value can contain (ui::ball_value_text): digits; `.` and K, M, B from
// compact counts and short costs; `$` and `≈` on the cost face; `%` and `…` while scanning; `!` failed;
// `–` no logs; `-` for a negative count or cost. The value is the same in English and Chinese.
const char32_t kBallCharacters[] = {U'0', U'1', U'2', U'3', U'4', U'5', U'6', U'7', U'8', U'9', U'.',
                                    U'%', U'K', U'M', U'B', U'$', U'≈', U'!', U'–', U'…', U'-'};

std::string utf8(char32_t ch) {
    std::string out;
    if (ch < 0x80) {
        out += static_cast<char>(ch);
    } else if (ch < 0x800) {
        out += static_cast<char>(0xC0 | (ch >> 6));
        out += static_cast<char>(0x80 | (ch & 0x3F));
    } else {
        out += static_cast<char>(0xE0 | (ch >> 12));
        out += static_cast<char>(0x80 | ((ch >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (ch & 0x3F));
    }
    return out;
}

// The cells a set of runs covers.
std::set<std::pair<int, int>> cells_of(const std::vector<burndot::PixelRun>& runs) {
    std::set<std::pair<int, int>> out;
    for (const auto& run : runs) {
        for (int x = run.x0; x < run.x1; ++x) out.insert({x, run.y});
    }
    return out;
}

}  // namespace

TEST(pixel_glyphs_cover_every_ball_value_character) {
    for (const char32_t ch : kBallCharacters) {
        CHECK(burndot::find_pixel_glyph(ch) != nullptr);
        CHECK(burndot::pixel_text_cells(utf8(ch)) > 0);
    }
    for (const char* value :
         {"\xE2\x89\x88$2.86", "\xE2\x89\x88$0.0042", "\xE2\x89\x88$1.2K", "\xE2\x89\x88$908M", "2.6M", "16.2M", "999",
          "1B", "40%", "100%", "!", "\xE2\x80\x93", "\xE2\x80\xA6", "\xE2\x89\x88$-1.00"})
        CHECK(burndot::pixel_text_cells(value) > 0);
    // Every compact count the tokens face can show.
    for (std::int64_t n : {0LL, 7LL, 999LL, 1000LL, 1500LL, 99'949LL, 640'000LL, 2'600'000LL, 16'200'000LL,
                           999'999'999LL, 1'000'000'000LL, 123'456'789'012LL, -1'500LL})
        CHECK(burndot::pixel_text_cells(burndot::compact_count(n)) > 0);
}

TEST(pixel_glyphs_fit_their_matrix_and_are_distinct) {
    const auto glyphs = burndot::pixel_glyphs();
    CHECK_EQ(glyphs.size(), std::size(kBallCharacters));
    std::set<char32_t> chars;
    std::set<std::pair<int, std::vector<std::uint8_t>>> shapes;
    for (const auto& g : glyphs) {
        CHECK(g.width >= 1 && g.width <= burndot::kPixelGlyphMaxWidth);
        bool any = false;
        for (const auto row : g.rows) {
            CHECK_EQ(row >> g.width, 0);  // nothing outside the glyph's width
            if (row != 0) any = true;
        }
        CHECK(any);
        CHECK(!g.on(-1, 0) && !g.on(g.width, 0) && !g.on(0, burndot::kPixelGlyphHeight));
        chars.insert(g.ch);
        shapes.insert({g.width, std::vector<std::uint8_t>(g.rows.begin(), g.rows.end())});
    }
    CHECK_EQ(chars.size(), glyphs.size());
    CHECK_EQ(shapes.size(), glyphs.size());
    // The pairs that must never be confused differ in more than one cell.
    const auto differing = [](char32_t a, char32_t b) {
        const auto* ga = burndot::find_pixel_glyph(a);
        const auto* gb = burndot::find_pixel_glyph(b);
        int count = 0;
        for (int y = 0; y < burndot::kPixelGlyphHeight; ++y)
            for (int x = 0; x < burndot::kPixelGlyphMaxWidth; ++x) count += ga->on(x, y) != gb->on(x, y) ? 1 : 0;
        return count;
    };
    CHECK(differing(U'0', U'8') >= 3);
    CHECK(differing(U'5', U'6') >= 3);
    CHECK(differing(U'$', U'5') >= 3);
    CHECK(differing(U'3', U'8') >= 3);
    CHECK(differing(U'B', U'8') >= 3);
    CHECK(burndot::find_pixel_glyph(U'a') == nullptr);
    CHECK(burndot::find_pixel_glyph(U'¥') == nullptr);  // ¥
}

TEST(pixel_text_layout_prefers_the_large_cell_and_centres) {
    // 2.6M: 5 + 1 + 5 + 5 cells and three gaps = 19 cells; 38 px at 2 px in a 46 x 16 box.
    auto layout = burndot::layout_pixel_text("2.6M", 46, 16, 2);
    CHECK(layout.fits);
    CHECK_EQ(layout.cell, 2);
    CHECK_EQ(layout.width, 38);
    CHECK_EQ(layout.height, 14);
    CHECK_EQ(layout.glyphs.size(), 4u);
    CHECK_EQ(layout.glyphs[0].x, 4);
    CHECK_EQ(layout.glyphs[0].y, 1);
    CHECK_EQ(layout.glyphs[1].x, 4 + 12);
    CHECK_EQ(layout.glyphs[2].x, 4 + 12 + 4);
    CHECK_EQ(layout.glyphs[3].x, 4 + 12 + 4 + 12);
    CHECK(layout.glyphs[1].glyph == burndot::find_pixel_glyph(U'.'));
    // ≈$2.86 is 31 cells: over 46 px at 2 px, so 1 px cells; at 150% (69 px, preferred 3) it fits at 2.
    layout = burndot::layout_pixel_text("\xE2\x89\x88$2.86", 46, 16, 2);
    CHECK(layout.fits);
    CHECK_EQ(layout.cell, 1);
    CHECK_EQ(layout.width, 31);
    CHECK_EQ(layout.glyphs[0].x, 7);
    CHECK_EQ(layout.glyphs[0].y, 4);
    layout = burndot::layout_pixel_text("\xE2\x89\x88$2.86", 69, 24, 3);
    CHECK_EQ(layout.cell, 2);
    CHECK_EQ(layout.glyphs[0].x, 3);
    // The height limits the cell too.
    layout = burndot::layout_pixel_text("!", 46, 10, 2);
    CHECK_EQ(layout.cell, 1);
    CHECK_EQ(layout.width, 1);
    CHECK_EQ(layout.glyphs[0].x, 22);
    // Never larger than preferred, never below 1.
    CHECK_EQ(burndot::layout_pixel_text("1", 400, 400, 2).cell, 2);
    CHECK_EQ(burndot::layout_pixel_text("1", 400, 400, 0).cell, 1);
}

TEST(pixel_text_layout_falls_back_without_dropping_characters) {
    // A character without a glyph: no pixel layout at all, so the system font draws the whole string.
    for (const char* text : {"", "today",
                             "\xE2\x89\x88\xC2\xA5"
                             "2.86",
                             "1 2", "2,600", "\xE2\x89\x88$2.86?"}) {
        const auto layout = burndot::layout_pixel_text(text, 100, 100, 2);
        CHECK(!layout.fits);
        CHECK(layout.glyphs.empty());
        CHECK_EQ(burndot::pixel_text_cells(text), -1);
    }
    // Malformed UTF-8.
    CHECK_EQ(burndot::pixel_text_cells("\xE2\x89"), -1);
    CHECK_EQ(burndot::pixel_text_cells("\xC0\xB0"), -1);  // overlong '0'
    CHECK_EQ(burndot::pixel_text_cells("\x80"), -1);
    // Too wide or too tall even at 1 px.
    CHECK(!burndot::layout_pixel_text("\xE2\x89\x88$2.86", 30, 16, 2).fits);
    CHECK(burndot::layout_pixel_text("\xE2\x89\x88$2.86", 31, 7, 2).fits);
    CHECK(!burndot::layout_pixel_text("\xE2\x89\x88$2.86", 31, 6, 2).fits);
    CHECK(!burndot::layout_pixel_text("1", 0, 16, 2).fits);
}

TEST(stepped_discs_are_symmetric_and_within_the_radius) {
    for (int d = 1; d <= 130; ++d) {
        const auto rows = burndot::stepped_disc(d);
        CHECK_EQ(static_cast<int>(rows.size()), d);  // every row of the grid has cells
        const double r = d / 2.0;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& run = rows[i];
            const auto& mirror = rows[rows.size() - 1 - i];
            CHECK_EQ(run.y, static_cast<int>(i));
            CHECK_EQ(run.x0 + run.x1, d);  // centred left to right
            CHECK_EQ(mirror.x0, run.x0);   // and top to bottom
            CHECK(run.x0 >= 0 && run.x1 <= d && run.x0 < run.x1);
            const double dy = run.y + 0.5 - r;
            const auto inside = [&](int x) {
                const double dx = x + 0.5 - r;
                return dx * dx + dy * dy <= r * r + 1e-9;
            };
            // The ends of the run are inside the radius and the cells beyond them are not.
            CHECK(inside(run.x0) && inside(run.x1 - 1));
            if (run.x0 > 0) CHECK(!inside(run.x0 - 1));
            // Rows widen towards the middle.
            if (i > 0 && static_cast<double>(i) < r) CHECK(rows[i - 1].x0 >= run.x0);
        }
    }
    CHECK(burndot::stepped_disc(0).empty());
    // The 100% ball: 62 cells across; its top row is 12 cells and its middle rows the full width.
    const auto ball = burndot::stepped_disc(62);
    CHECK_EQ(ball[0].x1 - ball[0].x0, 12);
    CHECK_EQ(ball[30].x0, 0);
}

TEST(stepped_rings_and_their_inner_disc_make_the_whole_disc) {
    for (const auto& [d, w] : {std::pair{62, 2}, std::pair{46, 2}, std::pair{76, 2}, std::pair{54, 2}, std::pair{7, 1},
                               std::pair{61, 3}, std::pair{4, 2}}) {
        const auto ring = cells_of(burndot::stepped_ring(d, w));
        const auto disc = cells_of(burndot::stepped_disc(d));
        std::set<std::pair<int, int>> inner;
        if (d - 2 * w > 0) {
            for (const auto& c : cells_of(burndot::stepped_disc(d - 2 * w))) inner.insert({c.first + w, c.second + w});
        }
        std::set<std::pair<int, int>> both = ring;
        for (const auto& c : inner) {
            CHECK(ring.count(c) == 0);  // no overlap
            both.insert(c);
        }
        CHECK(both == disc);
        // Symmetric in both axes.
        for (const auto& [x, y] : ring) {
            CHECK(ring.count({d - 1 - x, y}) == 1);
            CHECK(ring.count({x, d - 1 - y}) == 1);
        }
    }
    // Across the middle row the rim is exactly `width` cells on each side.
    for (const auto& run : burndot::stepped_ring(62, 2)) {
        if (run.y == 31) CHECK_EQ(run.x1 - run.x0, 2);
    }
    CHECK(burndot::stepped_ring(10, 0).empty());
}

TEST(cell_turn_runs_clockwise_from_twelve_o_clock) {
    // 61 cells: an odd grid with a cell exactly at the centre of each side.
    CHECK_NEAR(burndot::cell_turn(61, 30, 0), 0.0, 1e-9);
    CHECK_NEAR(burndot::cell_turn(61, 60, 30), 0.25, 1e-9);
    CHECK_NEAR(burndot::cell_turn(61, 30, 60), 0.5, 1e-9);
    CHECK_NEAR(burndot::cell_turn(61, 0, 30), 0.75, 1e-9);
    // Just left of 12 o'clock is nearly a whole turn, never 1.
    const double last = burndot::cell_turn(62, 30, 0);
    CHECK(last > 0.9 && last < 1.0);
    CHECK(burndot::cell_turn(62, 31, 0) < 0.1);
}

TEST(skin_mark_masks_parse_and_validate) {
    constexpr auto pixel = burndot::pixel_skin();
    CHECK_EQ(pixel.mark.size, 8);
    const char* expected[] = {"..###...", ".####...", "#####..#", "########",
                              "########", "########", ".######.", "..####.."};
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) CHECK_EQ(pixel.mark.on(x, y), expected[y][x] == '#');
    CHECK(!pixel.mark.on(8, 0));
    CHECK(!pixel.mark.on(0, -1));
    CHECK(burndot::builtin_skin().mark.empty());
    CHECK(burndot::builtin_skin(burndot::SkinChoice::Bite).mark.empty());

    std::string sixteen;
    for (int y = 0; y < 16; ++y) {
        if (y > 0) sixteen += '\n';
        sixteen += y == 0 ? std::string(16, '#') : std::string(16, '.');
    }
    const auto big = burndot::skin_mark_from_rows(sixteen);
    CHECK(big.has_value());
    CHECK_EQ(big->size, 16);
    CHECK(big->on(15, 0) && !big->on(0, 1));

    std::string seventeen;
    for (int y = 0; y < 17; ++y) {
        if (y > 0) seventeen += '\n';
        seventeen += std::string(17, '#');
    }
    CHECK(!burndot::skin_mark_from_rows(seventeen).has_value());
    const std::string eight_rows = "########\n########\n########\n########\n########\n########\n########\n########";
    CHECK(burndot::skin_mark_from_rows(eight_rows).has_value());
    CHECK(!burndot::skin_mark_from_rows(eight_rows + "\n").has_value());                // a trailing empty row
    CHECK(!burndot::skin_mark_from_rows(eight_rows.substr(0, 8 * 9 - 2)).has_value());  // a short last row
    CHECK(!burndot::skin_mark_from_rows("#######\n#######\n#######\n#######\n#######\n#######\n#######").has_value());
    CHECK(!burndot::skin_mark_from_rows("########\n########\n########\n########\n########\n########\n########")
               .has_value());  // 7 rows of 8
    CHECK(!burndot::skin_mark_from_rows("..##....\n" + eight_rows.substr(9, 7 * 9 - 1) + "x").has_value());
    CHECK(
        !burndot::skin_mark_from_rows("........\n........\n........\n........\n........\n........\n........\n........")
             .has_value());  // nothing on
    CHECK(!burndot::skin_mark_from_rows("").has_value());
}
