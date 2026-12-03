#include "burndot/pixel_shapes.hpp"

#include <cmath>

namespace burndot {
namespace {

// Cells from the centre column to the edge of row `y`: how many cell centres on one side of the
// vertical axis lie within the radius. With an even diameter the centres sit at 0.5, 1.5, ...; with an
// odd one at 0, 1, 2, ... (the centre cell counted once per side, so the run is 2 * half - 1 wide).
int half_run(int diameter, int y) {
    const double radius = diameter / 2.0;
    const double dy = y + 0.5 - radius;
    const double reach2 = radius * radius - dy * dy;
    if (reach2 < 0) return 0;
    const double reach = std::sqrt(reach2);
    // Even: centres at k - 0.5 for k = 1, 2, ...; odd: centres at k - 1 for k = 1, 2, ...
    const double first = diameter % 2 == 0 ? 0.5 : 0.0;
    if (reach < first) return 0;
    return static_cast<int>(std::floor(reach - first)) + 1;
}

// The run [x0, x1) of row y of the disc, centred in a grid `grid` cells wide.
bool disc_run(int diameter, int grid, int y, int& x0, int& x1) {
    const int half = half_run(diameter, y);
    if (half <= 0) return false;
    const int run = diameter % 2 == 0 ? 2 * half : 2 * half - 1;
    x0 = (grid - run) / 2;
    x1 = x0 + run;
    return true;
}

}  // namespace

std::vector<PixelRun> stepped_disc(int diameter) {
    std::vector<PixelRun> out;
    for (int y = 0; y < diameter; ++y) {
        int x0 = 0, x1 = 0;
        if (disc_run(diameter, diameter, y, x0, x1)) out.push_back({y, x0, x1});
    }
    return out;
}

std::vector<PixelRun> stepped_ring(int diameter, int width) {
    const int inner = diameter - 2 * width;
    if (width <= 0) return {};
    if (inner <= 0) return stepped_disc(diameter);
    std::vector<PixelRun> out;
    for (int y = 0; y < diameter; ++y) {
        int x0 = 0, x1 = 0;
        if (!disc_run(diameter, diameter, y, x0, x1)) continue;
        int i0 = 0, i1 = 0;
        const int iy = y - width;
        if (iy < 0 || iy >= inner || !disc_run(inner, diameter, iy, i0, i1)) {
            out.push_back({y, x0, x1});
            continue;
        }
        if (i0 > x0) out.push_back({y, x0, i0});
        if (x1 > i1) out.push_back({y, i1, x1});
    }
    return out;
}

double cell_turn(int diameter, int x, int y) {
    const double radius = diameter / 2.0;
    const double dx = x + 0.5 - radius;
    const double dy = y + 0.5 - radius;
    constexpr double kTau = 6.283185307179586;
    double turn = std::atan2(dx, -dy) / kTau;
    if (turn < 0) turn += 1;
    if (turn >= 1) turn -= 1;
    return turn;
}

}  // namespace burndot
