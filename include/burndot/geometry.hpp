#pragma once

// Pixel placement for the floating ball, the panel, and dialogs.
// Coordinates are physical pixels. Work-area right and bottom are exclusive,
// matching a Win32 RECT. The Windows layer adds the non-client frame before
// calling these functions, so the whole window is what gets clamped.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace burndot {

struct WorkArea {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    int width() const { return std::max(0, right - left); }
    int height() const { return std::max(0, bottom - top); }
};

struct PxRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct Placement {
    PxRect outer;
    bool shrunk = false;
    bool clamped = false;
};

enum class ScreenEdge { Left, Right, Top };

struct BallSpot {
    int x = 0;
    int y = 0;
    ScreenEdge edge = ScreenEdge::Right;
    // True when the ball is parked on the left, right, or top work-area edge.
    bool docked = false;
};

enum class RestAction { Stay, Wait, Snap };

struct RestPlan {
    RestAction action = RestAction::Stay;
    BallSpot spot;
};

inline constexpr int kSnapThresholdPx = 40;
inline constexpr int kSnapDwellMs = 1000;

inline Placement clamp_outer(WorkArea work, int x, int y, int w, int h) {
    Placement placed;
    const int limit_w = std::max(work.width(), 1);
    const int limit_h = std::max(work.height(), 1);
    if (w > limit_w) {
        w = limit_w;
        placed.shrunk = true;
    }
    if (h > limit_h) {
        h = limit_h;
        placed.shrunk = true;
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    const int min_x = work.left;
    const int min_y = work.top;
    const int max_x = work.left + limit_w - w;
    const int max_y = work.top + limit_h - h;
    int nx = std::min(std::max(x, min_x), max_x);
    int ny = std::min(std::max(y, min_y), max_y);
    placed.clamped = placed.shrunk || nx != x || ny != y;
    placed.outer = PxRect{nx, ny, w, h};
    return placed;
}

inline Placement center_in_work(WorkArea work, int w, int h) {
    const int limit_w = std::max(work.width(), 1);
    const int limit_h = std::max(work.height(), 1);
    const bool too_wide = w > limit_w;
    const bool too_tall = h > limit_h;
    const int fit_w = too_wide ? limit_w : std::max(w, 1);
    const int fit_h = too_tall ? limit_h : std::max(h, 1);
    const int x = work.left + (limit_w - fit_w) / 2;
    const int y = work.top + (limit_h - fit_h) / 2;
    Placement placed = clamp_outer(work, x, y, fit_w, fit_h);
    placed.shrunk = too_wide || too_tall;
    return placed;
}

inline BallSpot snap_ball(WorkArea work, int x, int y, int size) {
    if (size < 1) size = 1;
    const int mid = work.left + work.width() / 2;
    const int center = x + size / 2;
    BallSpot spot;
    spot.docked = true;
    spot.edge = center < mid ? ScreenEdge::Left : ScreenEdge::Right;
    spot.x = spot.edge == ScreenEdge::Left ? work.left : work.right - size;
    spot.y = y;
    if (spot.y < work.top) spot.y = work.top;
    if (spot.y > work.bottom - size) spot.y = work.bottom - size;
    if (spot.y < work.top) spot.y = work.top;
    return spot;
}

inline BallSpot default_ball(WorkArea work, int size) {
    if (size < 1) size = 1;
    const int y = work.top + (work.height() - size) / 2;
    return snap_ball(work, work.right - size, y, size);
}

// Park half of the ball outside the snapped edge. The rest stays visible.
inline BallSpot half_hide_ball(WorkArea work, BallSpot spot, int size) {
    if (size < 1) size = 1;
    const int visible = std::max(size / 2, 1);
    if (spot.edge == ScreenEdge::Left)
        spot.x = work.left - (size - visible);
    else if (spot.edge == ScreenEdge::Top)
        spot.y = work.top - (size - visible);
    else
        spot.x = work.right - visible;
    if (spot.edge != ScreenEdge::Top) {
        if (spot.y < work.top) spot.y = work.top;
        if (spot.y > work.bottom - size) spot.y = work.bottom - size;
        if (spot.y < work.top) spot.y = work.top;
    } else {
        if (spot.x < work.left) spot.x = work.left;
        if (spot.x > work.right - size) spot.x = work.right - size;
    }
    return spot;
}

// Open the panel on the side of the ball that has room, then clamp it. Vertically the panel hangs from
// the ball's top when the ball is in the upper half of the work area and stands on its bottom otherwise,
// so a change of panel height moves only the edge away from the ball.
inline Placement place_panel(WorkArea work, int ball_x, int ball_y, int ball_size, int panel_w, int panel_h, int gap) {
    const int limit_w = std::max(work.width(), 1);
    const int limit_h = std::max(work.height(), 1);
    const bool shrunk = panel_w > limit_w || panel_h > limit_h;
    const int fit_w = std::min(std::max(panel_w, 1), limit_w);
    const int fit_h = std::min(std::max(panel_h, 1), limit_h);
    const int room_left = ball_x - work.left;
    const int room_right = work.right - (ball_x + ball_size);
    int x = 0;
    if (room_left >= room_right)
        x = ball_x - gap - fit_w;
    else
        x = ball_x + ball_size + gap;
    const bool upper = ball_y + ball_size / 2 < work.top + limit_h / 2;
    const int y = upper ? ball_y : ball_y + ball_size - fit_h;
    Placement placed = clamp_outer(work, x, y, fit_w, fit_h);
    placed.shrunk = shrunk;
    return placed;
}

// A window `w` x `h` beside `anchor` (the ball, or the ball and its open card), `gap` away, on whichever
// side has more room; on the other side when only that one fits; its top level with the anchor's top,
// clamped to the work area. Centred in the work area when it fits on neither side. Used by Settings, so
// that it never covers the card.
inline Placement place_beside(WorkArea work, PxRect anchor, int w, int h, int gap) {
    const int room_left = anchor.x - work.left - gap;
    const int room_right = work.right - (anchor.x + anchor.w) - gap;
    const bool left_fits = room_left >= w, right_fits = room_right >= w;
    if (!left_fits && !right_fits) return center_in_work(work, w, h);
    const bool left = left_fits && (!right_fits || room_left > room_right);
    const int x = left ? anchor.x - gap - w : anchor.x + anchor.w + gap;
    return clamp_outer(work, x, anchor.y, w, h);
}

// Gap from the ball's outer side to a work-area edge. Negative means it crosses that edge.
inline bool near_side_edge(WorkArea work, int x, int size, int threshold_px, ScreenEdge& edge) {
    if (size < 1) size = 1;
    if (threshold_px < 0) threshold_px = 0;
    const int left_gap = x - work.left;
    const int right_gap = work.right - (x + size);
    const bool left = left_gap <= threshold_px;
    const bool right = right_gap <= threshold_px;
    if (!left && !right) return false;
    if (left && right)
        edge = left_gap <= right_gap ? ScreenEdge::Left : ScreenEdge::Right;
    else
        edge = left ? ScreenEdge::Left : ScreenEdge::Right;
    return true;
}

inline BallSpot clamp_ball(WorkArea work, int x, int y, int size) {
    if (size < 1) size = 1;
    const Placement placed = clamp_outer(work, x, y, size, size);
    BallSpot spot;
    spot.x = placed.outer.x;
    spot.y = placed.outer.y;
    spot.docked = false;
    const int mid = work.left + work.width() / 2;
    spot.edge = (spot.x + size / 2) < mid ? ScreenEdge::Left : ScreenEdge::Right;
    return spot;
}

// Whole-monitor rectangles of the monitors other than the one the ball is on.
using MonitorRects = std::vector<WorkArea>;

// True when half-hiding the ball at `spot` would put its hidden half on another monitor, where it
// stays visible. Such an edge is shared with that monitor and is not a dock edge.
inline bool hidden_half_reaches_other_monitor(WorkArea work, const BallSpot& spot, int size,
                                              const MonitorRects& others) {
    if (size < 1) size = 1;
    const BallSpot hidden = half_hide_ball(work, spot, size);
    for (const auto& other : others) {
        if (hidden.x < other.right && hidden.x + size > other.left && hidden.y < other.bottom &&
            hidden.y + size > other.top)
            return true;
    }
    return false;
}

inline BallSpot dock_to(WorkArea work, int x, int y, int size, ScreenEdge edge) {
    if (size < 1) size = 1;
    BallSpot spot;
    spot.docked = true;
    spot.edge = edge;
    if (edge == ScreenEdge::Top) {
        spot.y = work.top;
        spot.x = x;
        if (spot.x < work.left) spot.x = work.left;
        if (spot.x > work.right - size) spot.x = work.right - size;
    } else {
        spot.x = edge == ScreenEdge::Left ? work.left : std::max(work.left, work.right - size);
        spot.y = y;
        if (spot.y < work.top) spot.y = work.top;
        if (spot.y > work.bottom - size) spot.y = work.bottom - size;
        if (spot.y < work.top) spot.y = work.top;
    }
    return spot;
}

// Nearest of the left, right, and top edges inside the threshold. The bottom edge is not a dock,
// and neither is an edge shared with another monitor in `others`.
// An equal gap keeps the earlier side, so a corner stays on the left or right.
inline bool nearest_dock_edge(WorkArea work, int x, int y, int size, int threshold_px, ScreenEdge& edge,
                              const MonitorRects& others = {}) {
    if (size < 1) size = 1;
    if (threshold_px < 0) threshold_px = 0;
    const int gaps[] = {x - work.left, work.right - (x + size), y - work.top};
    const ScreenEdge edges[] = {ScreenEdge::Left, ScreenEdge::Right, ScreenEdge::Top};
    bool found = false;
    int best = threshold_px + 1;
    for (int i = 0; i < 3; ++i) {
        if (gaps[i] > threshold_px || gaps[i] >= best) continue;
        if (!others.empty() &&
            hidden_half_reaches_other_monitor(work, dock_to(work, x, y, size, edges[i]), size, others))
            continue;
        best = gaps[i];
        edge = edges[i];
        found = true;
    }
    return found;
}

// After a drag, stay put unless the clamped ball is within threshold_px of a side.
// Snapping waits until still_ms reaches dwell_ms. Dragging itself never calls this.
// `others` are the other monitors; an edge shared with one of them is never a snap target.
inline RestPlan plan_rest(WorkArea work, const MonitorRects& others, int x, int y, int size, int still_ms,
                          int threshold_px = kSnapThresholdPx, int dwell_ms = kSnapDwellMs) {
    const BallSpot free = clamp_ball(work, x, y, size);
    RestPlan plan;
    ScreenEdge edge = ScreenEdge::Right;
    if (!nearest_dock_edge(work, free.x, free.y, size, threshold_px, edge, others)) {
        plan.action = RestAction::Stay;
        plan.spot = free;
        return plan;
    }
    if (dwell_ms < 0) dwell_ms = 0;
    if (still_ms < dwell_ms) {
        plan.action = RestAction::Wait;
        plan.spot = free;
        plan.spot.edge = edge;
        return plan;
    }
    plan.action = RestAction::Snap;
    plan.spot = dock_to(work, free.x, free.y, size, edge);
    return plan;
}

inline RestPlan plan_rest(WorkArea work, int x, int y, int size, int still_ms, int threshold_px = kSnapThresholdPx,
                          int dwell_ms = kSnapDwellMs) {
    return plan_rest(work, MonitorRects{}, x, y, size, still_ms, threshold_px, dwell_ms);
}

// Restore a saved point. Clamp it into the work area. Dock only when that
// clamped point is already inside the snap threshold.
// A spot saved on an edge that is now shared with another monitor comes back undocked.
inline BallSpot restore_ball(WorkArea work, const MonitorRects& others, int saved_x, int saved_y, int size,
                             int threshold_px = kSnapThresholdPx) {
    const BallSpot free = clamp_ball(work, saved_x, saved_y, size);
    ScreenEdge edge = ScreenEdge::Right;
    if (!nearest_dock_edge(work, free.x, free.y, size, threshold_px, edge, others)) return free;
    return dock_to(work, free.x, free.y, size, edge);
}

inline BallSpot restore_ball(WorkArea work, int saved_x, int saved_y, int size, int threshold_px = kSnapThresholdPx) {
    return restore_ball(work, MonitorRects{}, saved_x, saved_y, size, threshold_px);
}

// The first-run and "Reset position" spot on the right edge. If that edge is shared with another
// monitor, the left edge; if both are, the same spot on the right, undocked so it never half-hides.
inline BallSpot default_ball(WorkArea work, const MonitorRects& others, int size) {
    const BallSpot right = default_ball(work, size);
    if (!hidden_half_reaches_other_monitor(work, right, size, others)) return right;
    const BallSpot left = dock_to(work, right.x, right.y, size, ScreenEdge::Left);
    if (!hidden_half_reaches_other_monitor(work, left, size, others)) return left;
    BallSpot free = right;
    free.docked = false;
    return free;
}

inline bool auto_hide_allowed(bool docked, bool hovering, bool dragging, bool panel_open) {
    return docked && !hovering && !dragging && !panel_open;
}

// The idle opacity (40 to 100) applies to a ball that rests: tucked at an edge, or idle in the open.
// Interaction (hover, focus, press, drag, an open card or menu) and high contrast keep it opaque.
inline int ball_opacity(int idle_percent, bool interactive, bool resting) {
    if (interactive || !resting) return 100;
    return std::clamp(idle_percent, 40, 100);
}

inline bool pointer_is_drag(int dx, int dy, int threshold_px = 4) {
    if (threshold_px < 0) threshold_px = 0;
    return std::abs(dx) > threshold_px || std::abs(dy) > threshold_px;
}

// The monitor whose work area contains the saved point. -1 when that monitor is gone.
inline int pick_monitor(int saved_x, int saved_y, const std::vector<WorkArea>& areas) {
    for (int i = 0; i < static_cast<int>(areas.size()); ++i) {
        const WorkArea& area = areas[static_cast<std::size_t>(i)];
        if (saved_x >= area.left && saved_x < area.right && saved_y >= area.top && saved_y < area.bottom) return i;
    }
    return -1;
}

// Smoothstep from start to target. elapsed_ms == 0 stays at start.
inline int ease_position(int start, int target, int elapsed_ms, int duration_ms) {
    if (duration_ms <= 0 || elapsed_ms >= duration_ms) return target;
    if (elapsed_ms <= 0) return start;
    const double t = static_cast<double>(elapsed_ms) / static_cast<double>(duration_ms);
    const double eased = t * t * (3.0 - 2.0 * t);
    return start + static_cast<int>(std::lround((static_cast<double>(target - start) * eased)));
}

// reduced_motion jumps to the target, matching SPI_GETCLIENTAREAANIMATION off.
inline int ease_position(int start, int target, int elapsed_ms, int duration_ms, bool reduced_motion) {
    if (reduced_motion) return target;
    return ease_position(start, target, elapsed_ms, duration_ms);
}

inline std::string compact_count(std::int64_t value) {
    const bool negative = value < 0;
    const double magnitude = std::fabs(static_cast<double>(value));
    const char* suffix = "";
    double scaled = magnitude;
    if (magnitude >= 1000000000.0) {
        scaled = magnitude / 1000000000.0;
        suffix = "B";
    } else if (magnitude >= 1000000.0) {
        scaled = magnitude / 1000000.0;
        suffix = "M";
    } else if (magnitude >= 1000.0) {
        scaled = magnitude / 1000.0;
        suffix = "K";
    } else {
        return std::to_string(value);
    }
    char buffer[32];
    if (scaled >= 100.0 || std::fabs(scaled - std::round(scaled)) < 0.05) {
        std::snprintf(buffer, sizeof(buffer), "%.0f%s", scaled, suffix);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%.1f%s", scaled, suffix);
    }
    std::string text = buffer;
    if (negative) text.insert(text.begin(), '-');
    return text;
}

}  // namespace burndot
