#include "test_runner.hpp"

#include "burndot/geometry.hpp"
#include "burndot/panel_layout.hpp"
#include "burndot/pixel_font.hpp"
#include "burndot/pixel_icons.hpp"
#include "burndot/pixel_shapes.hpp"
#include "burndot/skin.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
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

TEST(notched_rects_cut_each_corner_with_a_symmetric_staircase) {
    // The card frame at 100%: 2 steps of 1 px. Rows 0 and 1 are cut by 2 and 1, the rest are whole.
    auto rows = burndot::notched_rect(10, 6, 2, 1);
    CHECK_EQ(rows.size(), 6u);
    CHECK_EQ(rows[0].x0, 2);
    CHECK_EQ(rows[0].x1, 8);
    CHECK_EQ(rows[1].x0, 1);
    CHECK_EQ(rows[2].x0, 0);
    CHECK_EQ(rows[2].x1, 10);
    CHECK_EQ(rows[4].x0, 1);
    CHECK_EQ(rows[5].x0, 2);
    // At 150% a cell is 2 px: two rows per step.
    rows = burndot::notched_rect(20, 12, 2, 2);
    CHECK_EQ(rows[0].x0, 4);
    CHECK_EQ(rows[1].x0, 4);
    CHECK_EQ(rows[2].x0, 2);
    CHECK_EQ(rows[3].x0, 2);
    CHECK_EQ(rows[4].x0, 0);
    CHECK_EQ(rows[11].x0, 4);
    for (const auto& [w, h, steps, step] :
         {std::array{390, 581, 2, 1}, std::array{585, 870, 2, 2}, std::array{7, 5, 2, 1}, std::array{3, 3, 2, 2}}) {
        rows = burndot::notched_rect(w, h, steps, step);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& run = rows[i];
            CHECK(run.x0 >= 0 && run.x1 <= w && run.x0 < run.x1);
            CHECK_EQ(run.x0 + run.x1, w);                    // symmetric left to right
            CHECK_EQ(rows[rows.size() - 1 - i].x0, run.x0);  // and top to bottom
        }
    }
    // No steps: a plain rectangle. Nothing for an empty size.
    rows = burndot::notched_rect(4, 3, 0, 1);
    CHECK_EQ(rows.size(), 3u);
    for (const auto& run : rows) CHECK(run.x0 == 0 && run.x1 == 4);
    CHECK(burndot::notched_rect(0, 5, 2, 1).empty());
    CHECK(burndot::notched_rect(5, 0, 2, 1).empty());
}

TEST(notched_frames_outline_the_notched_rect_without_overlap) {
    for (const auto& [w, h, steps, step, border] :
         {std::array{12, 9, 2, 1, 1}, std::array{24, 18, 2, 2, 1}, std::array{12, 9, 2, 1, 2},
          std::array{390, 120, 2, 1, 1}, std::array{30, 30, 0, 1, 1}}) {
        const auto frame = cells_of(burndot::notched_frame(w, h, steps, step, border));
        const auto outer = cells_of(burndot::notched_rect(w, h, steps, step));
        const int b = border * step;
        std::set<std::pair<int, int>> inner;
        for (const auto& c : cells_of(burndot::notched_rect(w - 2 * b, h - 2 * b, std::max(0, steps - border), step)))
            inner.insert({c.first + b, c.second + b});
        std::set<std::pair<int, int>> both = frame;
        for (const auto& c : inner) {
            CHECK(frame.count(c) == 0);
            CHECK(outer.count(c) == 1);  // the inside lies within the outline
            both.insert(c);
        }
        CHECK(both == outer);  // outline and inside make the whole shape
    }
    // The 100% card corner: the top row from x = 2, then one diagonal cell at (1, 1), then the left column.
    const auto frame = cells_of(burndot::notched_frame(12, 9, 2, 1, 1));
    CHECK(frame.count({2, 0}) && frame.count({9, 0}) && !frame.count({1, 0}));
    CHECK(frame.count({1, 1}) && !frame.count({2, 1}) && !frame.count({0, 1}));
    CHECK(frame.count({0, 2}) && !frame.count({1, 2}));
    CHECK(frame.count({10, 1}) && frame.count({1, 7}) && frame.count({10, 7}));
    CHECK(burndot::notched_frame(12, 9, 2, 1, 0).empty());
}

TEST(token_share_segments_snap_to_whole_pixels_with_equal_gaps) {
    const std::vector<int> widths{182, 88, 0, 28, 7, 45};
    for (const double scale : {1.0, 1.25, 1.5, 1.75, 2.0}) {
        const double left = 30;
        const auto spans = burndot::snap_bar_segments(widths, left, 2, scale);
        CHECK_EQ(spans.size(), widths.size());
        const int gap = std::max(1, burndot::snap_px(2, scale));
        int previous = -1;
        for (std::size_t i = 0; i < widths.size(); ++i) {
            if (widths[i] <= 0) {
                CHECK_EQ(spans[i].x0, spans[i].x1);
                continue;
            }
            CHECK(spans[i].x1 > spans[i].x0);
            if (previous < 0)
                CHECK_EQ(spans[i].x0, burndot::snap_px(left, scale));
            else
                CHECK_EQ(spans[i].x0 - previous, gap);  // every gap the same, never an overlap
            // Each segment is within a pixel of its smooth width.
            CHECK(std::abs((spans[i].x1 - spans[i].x0) - widths[i] * scale) <= 1.5 + 1e-9);
            previous = spans[i].x1;
        }
        // The bar ends where the smooth bar ends: 182 + 88 + 28 + 7 + 45 DIPs and four gaps of 2.
        CHECK_EQ(previous, burndot::snap_px(left + 350 + 8, scale));
    }
    // A segment never collapses below 1 px.
    const auto tiny = burndot::snap_bar_segments({1, 1, 1}, 0, 2, 0.5);
    for (const auto& s : tiny) CHECK(s.x1 - s.x0 >= 1);
    CHECK(burndot::snap_bar_segments({}, 0, 2, 1).empty());
}

TEST(chart_columns_fit_with_one_gap_inside_their_hover_rings) {
    // The real 14-day chart: its slots, and each slot's hover ring as the window draws it (control_ring,
    // shifted by the card's 14-DIP shadow margin and snapped, the outline one cell thick, in high
    // contrast too). burndot::chart_columns gives each column the inside of the ring less a pixel of air.
    burndot::PanelModel model;
    burndot::PanelModelRow row;
    row.status = burndot::SourceStatus::Ok;
    row.show_numbers = true;
    row.tokens = 5;
    model.rows.push_back(row);
    const auto layout = burndot::layout_panel(model, -1, 900);
    CHECK(layout.show_chart);
    CHECK_EQ(layout.bars.size(), 14u);
    constexpr int kShadow = 14;
    const auto px = [](int dips, double scale) { return burndot::snap_px(dips + kShadow, scale); };
    for (const double scale : {1.0, 1.25, 1.5, 1.75, 2.0}) {
        const int line = burndot::pixel_cell_px(scale);
        std::vector<burndot::PixelSpan> rings;
        for (const auto& bar : layout.bars) {
            const auto ring = burndot::control_ring(layout, bar.id, bar.rect);
            rings.push_back({px(ring.x, scale), px(ring.right(), scale)});
        }
        const auto columns = burndot::chart_columns(rings, line);
        CHECK_EQ(columns.size(), layout.bars.size());
        if (columns.size() != layout.bars.size()) continue;
        const int gap = columns[1].x0 - columns[0].x1;
        // At least the smooth gap of 6 DIPs less a pixel, and no wider than two rings' lines and air
        // plus the 2 DIPs between rings and a pixel of rounding.
        CHECK(gap >= burndot::snap_px(6, scale) - 1);
        CHECK(gap <= 2 * (line + 1) + burndot::snap_px(2, scale) + 1);
        int narrow = columns[0].x1 - columns[0].x0, wide = narrow;
        for (std::size_t i = 0; i < columns.size(); ++i) {
            const auto& col = columns[i];
            const auto& slot = layout.bars[i].rect;
            narrow = std::min(narrow, col.x1 - col.x0);
            wide = std::max(wide, col.x1 - col.x0);
            // Inside its ring's line with a pixel of air on both sides, inside its slot and the chart.
            CHECK(col.x0 >= rings[i].x0 + line + 1 && col.x1 <= rings[i].x1 - line - 1);
            CHECK(col.x0 >= px(slot.x, scale) && col.x1 <= px(slot.right(), scale));
            CHECK(col.x0 >= px(layout.chart.x, scale) && col.x1 <= px(layout.chart.right(), scale));
            // Within a cell of the smooth column (3 DIPs inside the slot) on each side.
            CHECK(std::abs(col.x0 - burndot::snap_px(slot.x + kShadow + 3, scale)) <= line);
            CHECK(std::abs(col.x1 - burndot::snap_px(slot.right() + kShadow - 3, scale)) <= line);
            if (i > 0) CHECK_EQ(col.x0 - columns[i - 1].x1, gap);  // every gap the same, never an overlap
        }
        // The slots are 26 or 27 DIPs wide, so the widths may differ, but by at most a pixel or two.
        CHECK(narrow >= 1);
        CHECK(wide - narrow <= 2);
    }
    // Rings closer than the line and air allow: the widest room gap still spaces every column equally.
    const auto tight = burndot::chart_columns({{0, 20}, {21, 41}, {43, 63}}, 2);
    CHECK_EQ(tight.size(), 3u);
    if (tight.size() == 3u) CHECK_EQ(tight[1].x0 - tight[0].x1, tight[2].x0 - tight[1].x1);
    CHECK(burndot::chart_columns({}, 2).empty());
    CHECK(burndot::chart_columns({{0, 6}}, 2).empty());  // no room inside the line and air
}

TEST(fit_columns_prefers_wide_then_equal_columns) {
    // Rooms that hold three 10-pixel columns 2 pixels apart get exactly those.
    const auto even = burndot::fit_columns({{0, 10}, {12, 22}, {24, 34}}, 2);
    CHECK_EQ(even.size(), 3u);
    for (std::size_t i = 0; i < even.size(); ++i) {
        CHECK_EQ(even[i].x0, static_cast<int>(i) * 12);
        CHECK_EQ(even[i].x1, static_cast<int>(i) * 12 + 10);
    }
    // Uneven rooms: the narrowest column as wide as possible, then the widths as close as possible.
    const auto uneven = burndot::fit_columns({{0, 10}, {12, 23}, {25, 35}}, 2);
    CHECK_EQ(uneven.size(), 3u);
    int narrow = 100, wide = 0;
    for (const auto& c : uneven) {
        narrow = std::min(narrow, c.x1 - c.x0);
        wide = std::max(wide, c.x1 - c.x0);
    }
    CHECK_EQ(narrow, 10);
    CHECK_EQ(wide, 11);
    // One column centres in its room only when its width leaves room: here it fills it.
    const auto single = burndot::fit_columns({{3, 9}}, 2);
    CHECK_EQ(single.size(), 1u);
    CHECK_EQ(single[0].x0, 3);
    CHECK_EQ(single[0].x1, 9);
    // No layout: the second room starts too early for the gap. No rooms: nothing.
    CHECK(burndot::fit_columns({{0, 1}, {1, 2}}, 1).empty());
    CHECK(burndot::fit_columns({}, 2).empty());
    CHECK(burndot::fit_columns({{3, 3}}, 2).empty());
}

TEST(pixel_chevrons_fit_their_box_and_differ) {
    using burndot::PixelChevron;
    for (const auto& [arm, run] : {std::pair{2, 1}, std::pair{3, 2}, std::pair{5, 3}, std::pair{7, 4}}) {
        std::vector<std::set<std::pair<int, int>>> shapes;
        for (const auto direction : {PixelChevron::Right, PixelChevron::Down, PixelChevron::Up}) {
            const auto mask = burndot::pixel_chevron(direction, arm, run);
            if (direction == PixelChevron::Right) {
                CHECK_EQ(mask.width, arm + run);
                CHECK_EQ(mask.height, 2 * arm + 1);
            } else {
                CHECK_EQ(mask.width, 2 * arm + 1);
                CHECK_EQ(mask.height, arm + run);
            }
            const auto cells = cells_of(mask.runs);
            for (const auto& [x, y] : cells) CHECK(x >= 0 && x < mask.width && y >= 0 && y < mask.height);
            // Every row and column of the box has a cell: the chevron fills its box.
            for (int y = 0; y < mask.height; ++y) {
                bool any = false;
                for (int x = 0; x < mask.width; ++x) any = any || cells.count({x, y});
                CHECK(any);
            }
            for (int x = 0; x < mask.width; ++x) {
                bool any = false;
                for (int y = 0; y < mask.height; ++y) any = any || cells.count({x, y});
                CHECK(any);
            }
            shapes.push_back(cells);
        }
        CHECK(shapes[0] != shapes[1] && shapes[1] != shapes[2] && shapes[0] != shapes[2]);
        // Right points right: its tip is the middle row's last cell. Down is Right turned; Up is Down flipped.
        const auto right = shapes[0];
        CHECK(right.count({arm + run - 1, arm}));
        CHECK(!right.count({arm + run - 1, 0}));
        for (const auto& [x, y] : right) CHECK(shapes[1].count({y, x}));
        for (const auto& [x, y] : shapes[1]) CHECK(shapes[2].count({x, arm + run - 1 - y}));
        CHECK_EQ(shapes[1].size(), right.size());
        CHECK_EQ(shapes[2].size(), right.size());
    }
    // The card's chevron: arms of 2 cells and a stroke of 1, 3 x 5 cells (6 x 10 DIPs on the 2 DIP cell).
    const auto mask = burndot::pixel_chevron(PixelChevron::Right, 2, 1);
    CHECK_EQ(mask.width, 3);
    CHECK_EQ(mask.height, 5);
    CHECK_EQ(mask.runs.size(), 5u);
    CHECK_EQ(mask.runs[0].x0, 0);
    CHECK_EQ(mask.runs[0].x1, 1);
    CHECK_EQ(mask.runs[2].x0, 2);
    CHECK_EQ(mask.runs[2].x1, 3);
    CHECK_EQ(mask.runs[4].x0, 0);
    const auto down = burndot::pixel_chevron(PixelChevron::Down, 2, 1);
    CHECK_EQ(down.width, 5);
    CHECK_EQ(down.height, 3);
    CHECK(burndot::pixel_chevron(PixelChevron::Down, 0, 2).runs.empty());
}

TEST(pixel_icon_masks_are_square_non_empty_and_distinct) {
    using burndot::PixelIcon;
    const PixelIcon icons[] = {PixelIcon::Refresh, PixelIcon::Settings, PixelIcon::Close, PixelIcon::Warning};
    std::vector<std::pair<int, std::set<std::pair<int, int>>>> seen;  // size, cells
    for (const auto icon : icons) {
        const auto masks = burndot::pixel_icon_masks(icon);
        CHECK_EQ(masks.size(), 1u);
        int previous = 0;
        for (const auto& mask : masks) {
            CHECK(mask.icon == icon);
            CHECK(mask.size > previous);  // smallest first
            previous = mask.size;
            CHECK_EQ(mask.rows.size(), static_cast<std::size_t>(mask.size));
            std::set<std::pair<int, int>> cells;
            for (int y = 0; y < static_cast<int>(mask.rows.size()); ++y) {
                const auto row = mask.rows[static_cast<std::size_t>(y)];
                CHECK_EQ(row.size(), static_cast<std::size_t>(mask.size));
                for (int x = 0; x < static_cast<int>(row.size()); ++x) {
                    const char ch = row[static_cast<std::size_t>(x)];
                    CHECK(ch == '#' || ch == '.');
                    if (mask.on(x, y)) cells.insert({x, y});
                }
            }
            CHECK(!mask.on(-1, 0) && !mask.on(0, mask.size) && !mask.on(mask.size, 0));
            // The drawing fills its box: some cell is on in the first and last row and column.
            bool top = false, bottom = false, left = false, right = false;
            for (const auto& [x, y] : cells) {
                top = top || y == 0;
                bottom = bottom || y == mask.size - 1;
                left = left || x == 0;
                right = right || x == mask.size - 1;
            }
            CHECK(top && bottom && left && right);
            for (const auto& [size, other] : seen) CHECK(size != mask.size || other != cells);
            seen.emplace_back(mask.size, cells);
        }
    }
    CHECK_EQ(seen.size(), 4u);
    // Seven cells square: about 14 DIPs on the style's 2 DIP cell, where the font glyphs are 13.
    for (const auto icon : icons) CHECK_EQ(burndot::pixel_icon_masks(icon)[0].size, 7);
}

TEST(pixel_icon_masks_are_symmetric_as_their_shapes) {
    using burndot::PixelIcon;
    for (const auto& mask : burndot::pixel_icon_masks(PixelIcon::Close)) {
        const int n = mask.size - 1;
        for (int y = 0; y <= n; ++y) {
            for (int x = 0; x <= n; ++x) {
                CHECK_EQ(mask.on(x, y), mask.on(y, x));          // the main diagonal
                CHECK_EQ(mask.on(x, y), mask.on(n - y, n - x));  // the other diagonal
            }
        }
        // Both diagonals, one cell wide, and nothing else.
        for (int y = 0; y <= n; ++y)
            for (int x = 0; x <= n; ++x) CHECK_EQ(mask.on(x, y), x == y || x == n - y);
    }
    for (const auto& mask : burndot::pixel_icon_masks(PixelIcon::Settings)) {
        const int n = mask.size - 1;
        for (int y = 0; y <= n; ++y)
            for (int x = 0; x <= n; ++x) CHECK_EQ(mask.on(x, y), mask.on(n - y, x));  // a quarter turn
        CHECK(!mask.on(n / 2, n / 2));                                                // the centre hole
    }
    for (const auto& mask : burndot::pixel_icon_masks(PixelIcon::Warning)) {
        const int n = mask.size - 1;
        for (int y = 0; y <= n; ++y)
            for (int x = 0; x <= n; ++x) CHECK_EQ(mask.on(x, y), mask.on(n - x, y));  // left to right
        // A full base, a one-cell apex, and the exclamation mark cut out of the filled triangle on the
        // middle column: the stem (two cells), a filled cell, the dot, and the base.
        for (int x = 0; x <= n; ++x) CHECK(mask.on(x, n));
        CHECK(mask.on(n / 2, 0) && !mask.on(n / 2 - 1, 0));
        CHECK(mask.on(n / 2, 1) && !mask.on(n / 2, 2) && !mask.on(n / 2, 3));
        CHECK(mask.on(n / 2, n - 2) && !mask.on(n / 2, n - 1));
        // Filled: every row between the apex and the base is solid from edge to edge but for the mark.
        for (int y = 1; y < n; ++y) {
            int first = n, last = 0;
            for (int x = 0; x <= n; ++x)
                if (mask.on(x, y)) first = std::min(first, x), last = std::max(last, x);
            for (int x = first; x <= last; ++x) CHECK(mask.on(x, y) || x == n / 2);
        }
    }
    // Refresh is a turning arrow: not the same mirrored.
    for (const auto& mask : burndot::pixel_icon_masks(PixelIcon::Refresh)) {
        const int n = mask.size - 1;
        bool mirrored = true;
        for (int y = 0; y <= n; ++y)
            for (int x = 0; x <= n; ++x) mirrored = mirrored && mask.on(x, y) == mask.on(n - x, y);
        CHECK(!mirrored);
    }
}

TEST(pixel_icon_fit_stays_near_the_font_glyph) {
    using burndot::PixelIcon;
    // The card's icon font is 13 DIP; the pixel style's cell is 2 DIPs rounded to whole pixels.
    const struct {
        double scale;
        int cell;
        int px;
    } cases[] = {{1.0, 2, 14}, {1.25, 3, 21}, {1.5, 3, 21}, {1.75, 4, 28}, {2.0, 4, 28}, {3.0, 6, 42}};
    for (const auto icon : {PixelIcon::Refresh, PixelIcon::Settings, PixelIcon::Close, PixelIcon::Warning}) {
        for (const auto& c : cases) {
            CHECK_EQ(burndot::pixel_cell_px(c.scale), c.cell);
            const auto fit = burndot::fit_pixel_icon(icon, c.cell, 13 * c.scale);
            CHECK(fit.mask != nullptr);
            if (!fit.mask) continue;
            CHECK(fit.mask->icon == icon);
            CHECK_EQ(fit.mask->size, 7);
            CHECK_EQ(fit.cell, c.cell);
            CHECK_EQ(fit.px, c.px);
            // Never more than 4 DIPs larger than the glyph it replaces.
            CHECK(fit.px <= (13 + 4) * c.scale);
        }
        // A cell below 1 pixel is drawn at 1.
        CHECK_EQ(burndot::fit_pixel_icon(icon, 0, 13).cell, 1);
    }
}

TEST(pixel_cell_is_two_dips_in_whole_pixels) {
    CHECK_EQ(burndot::kPixelCellDips, 2);
    const struct {
        double scale;
        int cell;
    } cases[] = {{1.0, 2}, {1.25, 3}, {1.5, 3}, {1.75, 4}, {2.0, 4}, {2.25, 5}, {2.5, 5}, {3.0, 6}, {0.25, 1}};
    for (const auto& c : cases) CHECK_EQ(burndot::pixel_cell_px(c.scale), c.cell);
    // Never below 1 pixel.
    CHECK_EQ(burndot::pixel_cell_px(0.1), 1);
    CHECK_EQ(burndot::pixel_cell_px(0), 1);
}

TEST(card_corners_step_in_whole_cells_at_every_scale) {
    // The Pixel card: 2 steps (cardRadius) of one cell. Each corner is cut by 2 cells on the first cell
    // row and 1 on the second; the outline is one cell thick and turns the corner through one cell.
    for (const double scale : {1.0, 1.25, 1.5, 1.75, 2.0}) {
        const int cell = burndot::pixel_cell_px(scale);
        const int w = burndot::snap_px(390, scale), h = burndot::snap_px(581, scale);
        const auto rows = burndot::notched_rect(w, h, 2, cell);
        CHECK_EQ(static_cast<int>(rows.size()), h);
        for (int y = 0; y < cell; ++y) {
            CHECK_EQ(rows[static_cast<std::size_t>(y)].x0, 2 * cell);
            CHECK_EQ(rows[static_cast<std::size_t>(cell + y)].x0, cell);
            CHECK_EQ(rows[static_cast<std::size_t>(2 * cell + y)].x0, 0);
            CHECK_EQ(rows[static_cast<std::size_t>(h - 1 - y)].x0, 2 * cell);
        }
        const auto frame = cells_of(burndot::notched_frame(w, h, 2, cell, 1));
        // Every pixel of the corner's diagonal cell is on, and the outline is one cell thick on each side.
        for (int y = 0; y < cell; ++y) {
            for (int x = 0; x < cell; ++x) {
                CHECK(frame.count({cell + x, cell + y}) == 1);
                CHECK(frame.count({2 * cell + x, y}) == 1);
                CHECK(frame.count({x, 2 * cell + y}) == 1);
            }
        }
        CHECK(frame.count({2 * cell, cell}) == 0);
        CHECK(frame.count({cell, 2 * cell}) == 0);
        CHECK(frame.count({w / 2, cell}) == 0 && frame.count({w / 2, cell - 1}) == 1);
        CHECK(frame.count({cell, h / 2}) == 0 && frame.count({cell - 1, h / 2}) == 1);
    }
}

TEST(notched_outlines_keep_their_thickness_round_the_corner) {
    for (const auto& [w, h, line] : {std::array{20, 16, 2}, std::array{60, 30, 3}, std::array{48, 22, 4},
                                     std::array{9, 9, 2}, std::array{7, 5, 2}}) {
        const auto outline = cells_of(burndot::notched_outline(w, h, line));
        const bool notched = w >= 4 * line && h >= 4 * line;
        for (const auto& [x, y] : outline) {
            CHECK(x >= 0 && x < w && y >= 0 && y < h);
            CHECK(outline.count({w - 1 - x, y}) == 1);  // symmetric left to right
            CHECK(outline.count({x, h - 1 - y}) == 1);  // and top to bottom
        }
        // The corner cell is cut and the cell inside it is on; without room for a notch, the corner is square.
        CHECK(outline.count({0, 0}) == (notched ? 0u : 1u));
        CHECK(outline.count({line, line}) == (notched ? 1u : 0u));
        CHECK(outline.count({line - 1, line}) == 1);
        CHECK(outline.count({line, line - 1}) == 1);
        // The sides are `line` pixels thick and the inside is empty.
        for (int d = 0; d < line; ++d) {
            CHECK(outline.count({w / 2, d}) == 1);
            CHECK(outline.count({w / 2, h - 1 - d}) == 1);
            CHECK(outline.count({d, h / 2}) == 1);
            CHECK(outline.count({w - 1 - d, h / 2}) == 1);
        }
        if (w > 2 * line && h > 2 * line) CHECK(outline.count({w / 2, h / 2}) == 0);
        if (notched) {
            // Outline and notched fill together are the notched fill: nothing outside it.
            const auto fill = cells_of(burndot::notched_rect(w, h, 1, line));
            for (const auto& c : outline) CHECK(fill.count(c) == 1);
        }
    }
    // A 16 DIP chip at 100%: the top row from x = 2, the inner corner cell at (2, 2), the left side from y = 2.
    const auto chip = cells_of(burndot::notched_outline(30, 16, 2));
    CHECK(!chip.count({1, 1}) && chip.count({2, 0}) && chip.count({2, 2}) && chip.count({3, 3}));
    CHECK(!chip.count({4, 2}) && !chip.count({2, 4}) && chip.count({0, 2}) && chip.count({1, 13}));
    CHECK(burndot::notched_outline(0, 10, 2).empty());
    CHECK(burndot::notched_outline(10, 10, 0).empty());
}

TEST(hard_shadow_is_a_band_right_and_below_the_card) {
    for (const double scale : {1.0, 1.25, 1.5, 1.75, 2.0}) {
        const int cell = burndot::pixel_cell_px(scale);
        const int offset = burndot::kPixelShadowCells * cell;
        const int w = burndot::snap_px(390, scale), h = burndot::snap_px(300, scale);
        const auto shadow = cells_of(burndot::notched_shadow(w, h, 2, cell, offset));
        const auto body = cells_of(burndot::notched_rect(w, h, 2, cell));
        std::set<std::pair<int, int>> moved;
        for (const auto& [x, y] : body) moved.insert({x + offset, y + offset});
        // Exactly the moved shape less the body: nothing under the card and nothing above or left of it.
        std::set<std::pair<int, int>> expected;
        for (const auto& c : moved)
            if (!body.count(c)) expected.insert(c);
        CHECK(shadow == expected);
        for (const auto& [x, y] : shadow) CHECK(x >= offset && y >= offset);
        // `offset` pixels wide down the right side and along the bottom, 4 DIPs or a little more.
        for (int d = 0; d < offset; ++d) {
            CHECK(shadow.count({w + d, h / 2}) == 1);
            CHECK(shadow.count({w / 2, h + d}) == 1);
        }
        CHECK(shadow.count({w + offset, h / 2}) == 0);
        CHECK(offset >= burndot::snap_px(4, scale));
        // It stays inside the window's 14 DIP margin.
        CHECK(offset <= burndot::snap_px(14, scale));
    }
    CHECK(burndot::notched_shadow(10, 10, 2, 2, 0).empty());
}

TEST(pixel_ball_disc_sits_on_whole_cells_at_every_scale) {
    // The Pixel ball: a 64 DIP window, the face 60 DIPs across inside a 2 DIP rim.
    for (const double scale : {1.0, 1.25, 1.5, 1.75, 2.0}) {
        const int extent = burndot::snap_px(64, scale);
        const auto grid = burndot::pixel_ball_grid(extent, scale, 62, 2);
        CHECK_EQ(grid.cell, burndot::pixel_cell_px(scale));
        CHECK_EQ(grid.rim, 1);
        const int span = grid.diameter * grid.cell;
        // Within a cell of the smooth outer edge and never beyond it.
        CHECK(span <= 62 * scale + 1e-9);
        CHECK(span > 62 * scale - grid.cell);
        // Centred: the same margin on both sides, or one pixel more on the bottom right.
        CHECK(grid.origin >= 0);
        const int far = extent - grid.origin - span;
        CHECK(far == grid.origin || far == grid.origin + 1);
        // The rim's ring and the face's disc make the whole disc.
        const auto ring = cells_of(burndot::stepped_ring(grid.diameter, grid.rim));
        CHECK(!ring.empty());
        CHECK(static_cast<int>(burndot::stepped_disc(grid.diameter - 2 * grid.rim).size()) ==
              grid.diameter - 2 * grid.rim);
    }
    // The 100% ball: 31 cells of 2 px from pixel 1; at 150% 31 cells of 3 px from pixel 1.
    auto grid = burndot::pixel_ball_grid(64, 1.0, 62, 2);
    CHECK_EQ(grid.diameter, 31);
    CHECK_EQ(grid.origin, 1);
    grid = burndot::pixel_ball_grid(96, 1.5, 62, 2);
    CHECK_EQ(grid.diameter, 31);
    CHECK_EQ(grid.origin, 1);
    // A wider rim in whole cells: 3 DIPs is 2 cells, 1 DIP still 1.
    CHECK_EQ(burndot::pixel_ball_grid(64, 1.0, 63, 3).rim, 2);
    CHECK_EQ(burndot::pixel_ball_grid(64, 1.0, 61, 1).rim, 1);
}
