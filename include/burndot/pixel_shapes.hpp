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

}  // namespace burndot
