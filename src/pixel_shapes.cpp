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

// fit_columns with every width in [lo, hi]: the layout with the least total imbalance (how far each
// column is from the middle of its room), found column by column over every start in each room. Empty
// when none fits.
std::vector<PixelSpan> fit_columns_within(const std::vector<PixelSpan>& rooms, int gap, int lo, int hi) {
    const std::size_t n = rooms.size();
    // reach[i][x - rooms[i].x0]: the least imbalance of columns 0 .. i - 1 when column i starts at x
    // (-1: unreachable), and where column i - 1 starts.
    struct Reach {
        long long cost = -1;
        int from = 0;
    };
    std::vector<std::vector<Reach>> reach(n);
    for (std::size_t i = 0; i < n; ++i)
        reach[i].resize(static_cast<std::size_t>(std::max(0, rooms[i].x1 - rooms[i].x0)));
    for (auto& start : reach[0]) start.cost = 0;
    long long best = -1;
    int last_x0 = 0, last_x1 = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const PixelSpan room = rooms[i];
        for (int x0 = room.x0; x0 < room.x1; ++x0) {
            const Reach here = reach[i][static_cast<std::size_t>(x0 - room.x0)];
            if (here.cost < 0) continue;
            for (int w = lo; w <= hi && x0 + w <= room.x1; ++w) {
                const int x1 = x0 + w;
                const long long cost = here.cost + std::abs((x0 - room.x0) - (room.x1 - x1));
                if (i + 1 == n) {
                    if (best < 0 || cost < best) {
                        best = cost;
                        last_x0 = x0;
                        last_x1 = x1;
                    }
                    continue;
                }
                const int next = x1 + gap - rooms[i + 1].x0;
                if (next < 0 || next >= static_cast<int>(reach[i + 1].size())) continue;
                Reach& there = reach[i + 1][static_cast<std::size_t>(next)];
                if (there.cost < 0 || cost < there.cost) there = {cost, x0};
            }
        }
    }
    if (best < 0) return {};
    std::vector<PixelSpan> out(n);
    out[n - 1] = {last_x0, last_x1};
    for (std::size_t i = n - 1; i > 0; --i) {
        const int from = reach[i][static_cast<std::size_t>(out[i].x0 - rooms[i].x0)].from;
        out[i - 1] = {from, out[i].x0 - gap};
    }
    return out;
}

// The cells of `outer` not covered by `inner` moved (dx, dy). Both have at most one run per row, in
// row order; the result keeps row order and, within a row, left to right.
std::vector<PixelRun> subtract_runs(const std::vector<PixelRun>& outer, const std::vector<PixelRun>& inner, int dx,
                                    int dy) {
    std::vector<PixelRun> out;
    std::size_t i = 0;
    for (const auto& run : outer) {
        while (i < inner.size() && inner[i].y + dy < run.y) ++i;
        if (i == inner.size() || inner[i].y + dy != run.y) {
            out.push_back(run);
            continue;
        }
        const int i0 = std::max(run.x0, inner[i].x0 + dx), i1 = std::min(run.x1, inner[i].x1 + dx);
        if (i0 >= i1) {
            out.push_back(run);
            continue;
        }
        if (i0 > run.x0) out.push_back({run.y, run.x0, i0});
        if (run.x1 > i1) out.push_back({run.y, i1, run.x1});
    }
    return out;
}

}  // namespace

int pixel_cell_px(double scale) { return std::max(1, snap_px(kPixelCellDips, scale)); }

PixelBallGrid pixel_ball_grid(int extent, double scale, double outer_dips, double rim_dips) {
    PixelBallGrid grid;
    grid.cell = pixel_cell_px(scale);
    grid.diameter = std::max(0, static_cast<int>(std::floor(outer_dips * scale / grid.cell + 1e-9)));
    grid.origin = std::max(0, (extent - grid.diameter * grid.cell) / 2);
    grid.rim = std::max(1, static_cast<int>(std::lround(rim_dips / kPixelCellDips)));
    return grid;
}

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
    return subtract_runs(outer, inner, b, b);
}

std::vector<PixelRun> notched_outline(int width, int height, int line) {
    if (width < 1 || height < 1 || line < 1) return {};
    const int steps = width >= 4 * line && height >= 4 * line ? 1 : 0;
    const auto outer = notched_rect(width, height, steps, line);
    const auto inner = notched_rect(width - 2 * line, height - 2 * line, steps, line);
    return subtract_runs(outer, inner, line, line);
}

std::vector<PixelRun> notched_shadow(int width, int height, int steps, int step, int offset) {
    offset = std::max(0, offset);
    const auto body = notched_rect(width, height, steps, step);
    std::vector<PixelRun> moved;
    for (const auto& run : body) moved.push_back({run.y + offset, run.x0 + offset, run.x1 + offset});
    return subtract_runs(moved, body, 0, 0);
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

std::vector<PixelSpan> fit_columns(const std::vector<PixelSpan>& rooms, int gap) {
    if (rooms.empty()) return {};
    gap = std::max(0, gap);
    int narrowest = rooms[0].x1 - rooms[0].x0, widest = narrowest;
    for (const auto& room : rooms) {
        narrowest = std::min(narrowest, room.x1 - room.x0);
        widest = std::max(widest, room.x1 - room.x0);
    }
    // Allowing more widths only adds layouts, so whether some layout fits grows as the narrowest width
    // falls and as the widest rises: search each bound by halving.
    const auto fits = [&](int lo, int hi) { return !fit_columns_within(rooms, gap, lo, hi).empty(); };
    if (narrowest < 1 || !fits(1, widest)) return {};
    int lo = 1;  // fits with the narrowest width lo; the answer is in [lo, narrowest]
    for (int top = narrowest; lo < top;) {
        const int mid = lo + (top - lo + 1) / 2;
        if (fits(mid, widest))
            lo = mid;
        else
            top = mid - 1;
    }
    int hi = widest;  // fits with the widest width hi; the answer is in [lo, hi]
    for (int bottom = lo; bottom < hi;) {
        const int mid = bottom + (hi - bottom) / 2;
        if (fits(lo, mid))
            hi = mid;
        else
            bottom = mid + 1;
    }
    return fit_columns_within(rooms, gap, lo, hi);
}

std::vector<PixelSpan> chart_columns(const std::vector<PixelSpan>& rings, int line) {
    std::vector<PixelSpan> rooms;
    for (const auto& ring : rings) rooms.push_back({ring.x0 + line + 1, ring.x1 - line - 1});
    int gap = 1;
    for (std::size_t i = 1; i < rooms.size(); ++i) gap = std::max(gap, rooms[i].x0 - rooms[i - 1].x1);
    return fit_columns(rooms, gap);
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
