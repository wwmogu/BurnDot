#include "burndot/pixel_icons.hpp"

#include <array>
#include <cmath>

namespace burndot {
namespace {

using Rows13 = std::array<std::string_view, 13>;
using Rows11 = std::array<std::string_view, 11>;

// Refresh: a ring open on the right below a filled arrow head in the top right corner, the arc running
// clockwise over the top into the head.
constexpr Rows13 kRefresh13{
    "....#####...#",  //
    "..##.......##",  //
    ".#........###",  //
    ".#.......####",  //
    "#............",  //
    "#...........#",  //
    "#...........#",  //
    "#...........#",  //
    "#...........#",  //
    ".#.........#.",  //
    ".#.........#.",  //
    "..##.....##..",  //
    "....#####....",  //
};
constexpr Rows11 kRefresh11{
    "...####...#",  //
    ".##......##",  //
    ".#......###",  //
    "#......####",  //
    "#..........",  //
    "#.........#",  //
    "#.........#",  //
    "#.........#",  //
    ".#.......#.",  //
    ".##.....##.",  //
    "...#####...",  //
};

// Settings: a ring with eight square teeth around a centre hole.
constexpr Rows13 kSettings13{
    ".....###.....",  //
    "..#.#####.#..",  //
    ".####...####.",  //
    "..#.......#..",  //
    ".##.......##.",  //
    "##...###...##",  //
    "##...#.#...##",  //
    "##...###...##",  //
    ".##.......##.",  //
    "..#.......#..",  //
    ".####...####.",  //
    "..#.#####.#..",  //
    ".....###.....",  //
};
constexpr Rows11 kSettings11{
    "....###....",  //
    ".##.###.##.",  //
    ".#########.",  //
    "..#.....#..",  //
    "###.....###",  //
    "###.....###",  //
    "###.....###",  //
    "..#.....#..",  //
    ".#########.",  //
    ".##.###.##.",  //
    "....###....",  //
};

// Close: the two diagonals, one cell wide.
constexpr Rows13 kClose13{
    "#...........#",  //
    ".#.........#.",  //
    "..#.......#..",  //
    "...#.....#...",  //
    "....#...#....",  //
    ".....#.#.....",  //
    "......#......",  //
    ".....#.#.....",  //
    "....#...#....",  //
    "...#.....#...",  //
    "..#.......#..",  //
    ".#.........#.",  //
    "#...........#",  //
};
constexpr Rows11 kClose11{
    "#.........#",  //
    ".#.......#.",  //
    "..#.....#..",  //
    "...#...#...",  //
    "....#.#....",  //
    ".....#.....",  //
    "....#.#....",  //
    "...#...#...",  //
    "..#.....#..",  //
    ".#.......#.",  //
    "#.........#",  //
};

// Warning: a triangle outline whose sides step one cell every two rows, with an exclamation mark.
constexpr Rows13 kWarning13{
    "......#......",  //
    "......#......",  //
    ".....#.#.....",  //
    ".....#.#.....",  //
    "....#...#....",  //
    "....#.#.#....",  //
    "...#..#..#...",  //
    "...#..#..#...",  //
    "..#...#...#..",  //
    "..#.......#..",  //
    ".#....#....#.",  //
    ".#.........#.",  //
    "#############",  //
};
constexpr Rows11 kWarning11{
    ".....#.....",  //
    ".....#.....",  //
    "....#.#....",  //
    "....#.#....",  //
    "...#...#...",  //
    "...#.#.#...",  //
    "..#..#..#..",  //
    "..#.....#..",  //
    ".#...#...#.",  //
    ".#.......#.",  //
    "###########",  //
};

constexpr std::array<PixelIconMask, 2> kRefresh{
    {{PixelIcon::Refresh, 11, kRefresh11}, {PixelIcon::Refresh, 13, kRefresh13}}};
constexpr std::array<PixelIconMask, 2> kSettings{
    {{PixelIcon::Settings, 11, kSettings11}, {PixelIcon::Settings, 13, kSettings13}}};
constexpr std::array<PixelIconMask, 2> kClose{{{PixelIcon::Close, 11, kClose11}, {PixelIcon::Close, 13, kClose13}}};
constexpr std::array<PixelIconMask, 2> kWarning{
    {{PixelIcon::Warning, 11, kWarning11}, {PixelIcon::Warning, 13, kWarning13}}};

}  // namespace

std::span<const PixelIconMask> pixel_icon_masks(PixelIcon icon) {
    switch (icon) {
        case PixelIcon::Refresh:
            return kRefresh;
        case PixelIcon::Settings:
            return kSettings;
        case PixelIcon::Close:
            return kClose;
        case PixelIcon::Warning:
            return kWarning;
    }
    return {};
}

PixelIconFit fit_pixel_icon(PixelIcon icon, int cell, double glyph_px) {
    PixelIconFit best;
    if (cell < 1) cell = 1;
    for (const auto& mask : pixel_icon_masks(icon)) {
        const int px = mask.size * cell;
        // The masks come smallest first, so a tie (<=) goes to the larger.
        if (!best.mask || std::abs(px - glyph_px) <= std::abs(best.px - glyph_px)) best = {&mask, cell, px};
    }
    return best;
}

}  // namespace burndot
