#pragma once

// Stepped shapes for the pixel style: discs and rings built from square cells, as rows of runs.
// Pure arithmetic in cell units, no Win32 types; the painters scale a cell to whole device pixels.

#include <vector>

namespace burndot {

// The cells [x0, x1) of row y. Cell (0, 0) is the top-left cell of the shape's square grid.
struct PixelRun {
    int y = 0;
    int x0 = 0;
    int x1 = 0;
};

// A filled disc `diameter` cells across, in a `diameter` x `diameter` grid. A cell is in the disc when
// its centre is within diameter / 2 of the grid's centre (the midpoint rule), so the rows are
// symmetric left to right and top to bottom. One run per row; empty for a diameter below 1.
std::vector<PixelRun> stepped_disc(int diameter);

// The ring between the disc `diameter` cells across and the disc `width` cells smaller on every side,
// in the same `diameter` x `diameter` grid: one run per row where the inner disc does not reach, two
// (left and right) where it does. The whole disc when width * 2 >= diameter.
std::vector<PixelRun> stepped_ring(int diameter, int width);

// Where a cell's centre lies around the grid's centre, as a fraction of a turn clockwise from 12
// o'clock: 0 <= turn < 1. Used to colour the first part of a ring as progress.
double cell_turn(int diameter, int x, int y);

// ---- The card in the pixel style. These work in device pixels: a run's x and y are pixels. ----

// [x0, x1) on one axis, in device pixels.
struct PixelSpan {
    int x0 = 0;
    int x1 = 0;
};

// `dips` times `scale` (device pixels per DIP), rounded to the nearest whole pixel, halves away from zero.
int snap_px(double dips, double scale);

// A rectangle `width` x `height` pixels whose four corners are cut by a staircase of `steps` steps, each
// `step` pixels wide and tall (the card frame: 2 steps of one cell). Row y is cut by
// max(0, steps - min(y, height - 1 - y) / step) * step pixels at each end. One run per row; rows that
// the cuts would empty are left out. Empty for a size below 1; a plain rectangle for 0 steps.
std::vector<PixelRun> notched_rect(int width, int height, int steps, int step);

// The outline `border` steps thick of notched_rect(width, height, steps, step): the notched rectangle
// less the notched rectangle `border * step` pixels smaller on every side with `steps - border` steps
// (at least 0). With steps 2 and border 1 the corner is one diagonal step: the outline runs straight
// along each side and turns the corner through one step-sized cell.
std::vector<PixelRun> notched_frame(int width, int height, int steps, int step, int border);

// The token share bar on whole pixels. `widths` are the segment widths in DIPs (token_share_widths; 0
// or less: no segment), laid out from `left` DIPs with `gap` DIPs between segments, as the smooth bar
// does. Each segment's left edge is the previous segment's right edge plus the gap in whole pixels
// (the same for every gap), and its right edge is its DIP right edge rounded, so segments never
// overlap, every gap is equally wide, and the last segment ends where the smooth bar ends. A segment is
// at least 1 pixel wide. One span per entry of `widths`; an empty span (x0 == x1) for no segment.
std::vector<PixelSpan> snap_bar_segments(const std::vector<int>& widths, double left, int gap, double scale);

// A row of columns on whole pixels with one gap between them (the daily chart). Column i lies within
// rooms[i], in device pixels, and column i + 1 starts exactly `gap` pixels after column i ends. Of the
// layouts that fit, the one whose narrowest column is widest; then the one whose widths differ least (all
// equal where the rooms allow); then the one whose columns sit nearest the middle of their rooms (summed
// over the columns), a tie going to the earlier start. Empty when no layout of columns at least 1 pixel
// wide fits, or when `rooms` is empty.
std::vector<PixelSpan> fit_columns(const std::vector<PixelSpan>& rooms, int gap);

// A chevron drawn as a one-pixel staircase, the pixel version of the card's stroked chevrons.
enum class PixelChevron { Right, Down, Up };

// A shape in a `width` x `height` pixel grid, as rows of runs (cell (0, 0) is the top-left pixel).
struct PixelMask {
    int width = 0;
    int height = 0;
    std::vector<PixelRun> runs;
};

// A chevron whose arms are `arm` pixels long on the short axis and whose stroke is `run` pixels along
// the long axis: Right is (arm + run) x (2 * arm + 1), a run per row stepping 1 pixel right and back;
// Down is the same turned a quarter clockwise, Up is Down upside down. Empty for arm < 1 or run < 1.
PixelMask pixel_chevron(PixelChevron direction, int arm, int run);

}  // namespace burndot
