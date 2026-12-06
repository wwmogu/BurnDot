#pragma once
// Shared by details_window.cpp (the window) and details_view.cpp (what it shows): the layout in DIPs and
// the control ids. Internal to the Details window.
#include "details_window.hpp"

namespace ui::details_detail {

// The range and the cost/tokens switch sit in a fixed band at the top; the analysis scrolls under it;
// Close sits in a bar at the bottom.
inline constexpr int kTop = 64;
inline constexpr int kBarHeight = 56;
inline constexpr int kLeft = 24, kRight = DetailsWindow::kWidth - 24;
inline constexpr int kRow = 32;
inline constexpr int kGap = 12;  // from the ball and card
inline constexpr int kChartHeight = 180;
inline constexpr int kChartLabel = 18;  // above the bars: the scale and the day under the mouse
inline constexpr int kLegendRow = 22;
inline constexpr int kLegendColumns = 3;

// Control ids, unique in the window.
inline constexpr int kRange = 1;
inline constexpr int kMetric = 2;
inline constexpr int kClose = 3;
inline constexpr int kTrendHeader = 10;

}  // namespace ui::details_detail
