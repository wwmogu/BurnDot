#include "burndot/pixel_shapes.hpp"

#include <algorithm>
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

int snap_px(double dips, double scale) { return static_cast<int>(std::lround(dips * scale)); }

std::vector<PixelRun> notched_rect(int width, int height, int steps, int step) {
    std::vector<PixelRun> out;
    if (width < 1 || height < 1) return out;
    steps = std::max(0, steps);
    step = std::max(1, step);
    for (int y = 0; y < height; ++y) {
        const int level = std::min(y, height - 1 - y) / step;
        const int cut = std::max(0, steps - level) * step;
        if (2 * cut >= width) continue;
        out.push_back({y, cut, width - cut});
    }
    return out;
}

std::vector<PixelRun> notched_frame(int width, int height, int steps, int step, int border) {
    const auto outer = notched_rect(width, height, steps, step);
    step = std::max(1, step);
    const int b = std::max(0, border) * step;
    if (b == 0) return {};
    const auto inner = notched_rect(width - 2 * b, height - 2 * b, std::max(0, steps - border), step);
    std::vector<PixelRun> out;
    std::size_t i = 0;
    for (const auto& run : outer) {
        while (i < inner.size() && inner[i].y + b < run.y) ++i;
        if (i == inner.size() || inner[i].y + b != run.y) {
            out.push_back(run);
            continue;
        }
        const int i0 = inner[i].x0 + b, i1 = inner[i].x1 + b;
        if (i0 > run.x0) out.push_back({run.y, run.x0, i0});
        if (run.x1 > i1) out.push_back({run.y, i1, run.x1});
    }
    return out;
}

std::vector<PixelSpan> snap_bar_segments(const std::vector<int>& widths, double left, int gap, double scale) {
    std::vector<PixelSpan> out(widths.size());
    const int gap_px = gap > 0 ? std::max(1, snap_px(gap, scale)) : 0;
    double x = left;
    bool first = true;
    int previous = 0;
    for (std::size_t i = 0; i < widths.size(); ++i) {
        if (widths[i] <= 0) continue;
        const int x0 = first ? snap_px(x, scale) : previous + gap_px;
        const int x1 = std::max(x0 + 1, snap_px(x + widths[i], scale));
        out[i] = {x0, x1};
        previous = x1;
        first = false;
        x += widths[i] + gap;
    }
    return out;
}

PixelMask pixel_chevron(PixelChevron direction, int arm, int run) {
    PixelMask mask;
    if (arm < 1 || run < 1) return mask;
    const int span = 2 * arm + 1;
    // Along the long axis, position i of the span; across it, the stroke starts at offset(i).
    const auto offset = [&](int i) { return std::min(i, span - 1 - i); };
    if (direction == PixelChevron::Right) {
        mask.width = arm + run;
        mask.height = span;
        for (int y = 0; y < span; ++y) mask.runs.push_back({y, offset(y), offset(y) + run});
        return mask;
    }
    mask.width = span;
    mask.height = arm + run;
    for (int y = 0; y < mask.height; ++y) {
        // Down: column x is on where offset(x) <= row < offset(x) + run. Up: the rows counted from the bottom.
        const int row = direction == PixelChevron::Down ? y : mask.height - 1 - y;
        for (int x = 0; x < span;) {
            const auto on = [&](int c) { return offset(c) <= row && row < offset(c) + run; };
            if (!on(x)) {
                ++x;
                continue;
            }
            int end = x;
            while (end < span && on(end)) ++end;
            mask.runs.push_back({y, x, end});
            x = end;
        }
    }
    return mask;
}

}  // namespace burndot
