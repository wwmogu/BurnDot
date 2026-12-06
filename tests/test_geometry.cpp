#include "test_runner.hpp"

#include "burndot/geometry.hpp"
#include "burndot/panel_layout.hpp"
#include "burndot/zones.hpp"
#include "burndot/diagnose.hpp"
#include "burndot/discover.hpp"
#include "burndot/i18n.hpp"
#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace {
// The card's first source row id.
constexpr int kRow = static_cast<int>(burndot::PanelHit::RowBase);
}  // namespace

TEST(clamp_keeps_a_dialog_inside_the_work_area) {
    const burndot::WorkArea work{0, 40, 1280, 800};
    const auto centered = burndot::center_in_work(work, 460, 390);
    CHECK(!centered.shrunk);
    CHECK(centered.outer.x >= work.left);
    CHECK(centered.outer.y >= work.top);
    CHECK(centered.outer.x + centered.outer.w <= work.right);
    CHECK(centered.outer.y + centered.outer.h <= work.bottom);
    CHECK_EQ(centered.outer.w, 460);
    CHECK_EQ(centered.outer.h, 390);

    const auto low = burndot::clamp_outer(work, 100, 700, 460, 390);
    CHECK(low.clamped);
    CHECK(!low.shrunk);
    CHECK_EQ(low.outer.y, 800 - 390);
    CHECK_EQ(low.outer.x, 100);
    CHECK(low.outer.y + low.outer.h <= work.bottom);
}

TEST(a_dialog_taller_than_the_work_area_shrinks_to_fit) {
    const burndot::WorkArea work{10, 20, 810, 420};
    const auto placed = burndot::center_in_work(work, 900, 700);
    CHECK(placed.shrunk);
    CHECK_EQ(placed.outer.x, 10);
    CHECK_EQ(placed.outer.y, 20);
    CHECK_EQ(placed.outer.w, 800);
    CHECK_EQ(placed.outer.h, 400);
}

TEST(ball_snaps_to_the_nearest_edge_and_can_half_hide) {
    const burndot::WorkArea work{0, 0, 800, 600};
    const auto right = burndot::snap_ball(work, 500, 100, 72);
    CHECK(right.edge == burndot::ScreenEdge::Right);
    CHECK_EQ(right.x, 800 - 72);
    CHECK_EQ(right.y, 100);

    const auto low_left = burndot::snap_ball(work, 10, 1000, 72);
    CHECK(low_left.edge == burndot::ScreenEdge::Left);
    CHECK_EQ(low_left.x, 0);
    CHECK_EQ(low_left.y, 600 - 72);

    const auto home = burndot::default_ball(work, 72);
    CHECK(home.edge == burndot::ScreenEdge::Right);
    CHECK_EQ(home.x, 800 - 72);
    CHECK_EQ(home.y, (600 - 72) / 2);

    const auto hidden = burndot::half_hide_ball(work, home, 72);
    CHECK_EQ(hidden.x, 800 - 36);
    CHECK_EQ(hidden.y, home.y);
    CHECK(hidden.x + 72 > work.right);
    CHECK(hidden.x < work.right);
}

TEST(panel_opens_on_the_side_with_room_and_stays_inside) {
    const burndot::WorkArea work{0, 0, 1000, 700};
    const auto ball = burndot::default_ball(work, 64);
    const auto panel = burndot::place_panel(work, ball.x, ball.y, 64, 420, 560, 12);
    CHECK(panel.outer.x + panel.outer.w <= ball.x);
    CHECK(panel.outer.x >= work.left);
    CHECK(panel.outer.y >= work.top);
    CHECK(panel.outer.y + panel.outer.h <= work.bottom);

    const auto tight = burndot::place_panel(work, ball.x, ball.y, 64, 900, 900, 12);
    CHECK(tight.shrunk);
    CHECK(tight.outer.x >= work.left);
    CHECK(tight.outer.y >= work.top);
    CHECK(tight.outer.x + tight.outer.w <= work.right);
    CHECK(tight.outer.y + tight.outer.h <= work.bottom);
}

TEST(panel_hangs_from_the_ball_so_a_height_change_moves_one_edge) {
    const burndot::WorkArea work{0, 0, 1000, 800};
    // Upper half: the top edge stays at the ball's top whatever the height.
    const auto short_top = burndot::place_panel(work, 900, 100, 64, 420, 300, 12);
    const auto tall_top = burndot::place_panel(work, 900, 100, 64, 420, 500, 12);
    CHECK_EQ(short_top.outer.y, 100);
    CHECK_EQ(tall_top.outer.y, 100);
    // Lower half: the bottom edge stays at the ball's bottom.
    const auto short_low = burndot::place_panel(work, 900, 600, 64, 420, 300, 12);
    const auto tall_low = burndot::place_panel(work, 900, 600, 64, 420, 500, 12);
    CHECK_EQ(short_low.outer.y + short_low.outer.h, 664);
    CHECK_EQ(tall_low.outer.y + tall_low.outer.h, 664);
    // Near an edge it is still clamped into the work area.
    const auto clamped = burndot::place_panel(work, 900, 380, 64, 420, 700, 12);
    CHECK(clamped.outer.y >= work.top);
    CHECK(clamped.outer.y + clamped.outer.h <= work.bottom);
}

TEST(drag_threshold_and_ease_and_compact_counts) {
    CHECK(!burndot::pointer_is_drag(4, 0, 4));
    CHECK(!burndot::pointer_is_drag(0, -4, 4));
    CHECK(burndot::pointer_is_drag(5, 0, 4));
    CHECK(burndot::pointer_is_drag(-1, 5, 4));
    CHECK_EQ(burndot::ease_position(0, 100, 0, 200), 0);
    CHECK_EQ(burndot::ease_position(0, 100, 200, 200), 100);
    CHECK_EQ(burndot::ease_position(0, 100, 100, 200), 50);
    CHECK_EQ(burndot::ease_position(0, 100, 0, 200, true), 100);
    CHECK_EQ(burndot::compact_count(999), "999");
    CHECK_EQ(burndot::compact_count(1500), "1.5K");
    CHECK_EQ(burndot::compact_count(16200000), "16.2M");
    CHECK_EQ(burndot::compact_count(1000000), "1M");
}

TEST(proximity_snap_waits_and_a_free_position_stays) {
    const burndot::WorkArea work{0, 0, 800, 600};
    const auto far = burndot::plan_rest(work, 300, 200, 64, 5000);
    CHECK(far.action == burndot::RestAction::Stay);
    CHECK(!far.spot.docked);
    CHECK_EQ(far.spot.x, 300);
    CHECK_EQ(far.spot.y, 200);

    const auto close = burndot::plan_rest(work, 800 - 64 - 20, 80, 64, 0);
    CHECK(close.action == burndot::RestAction::Wait);
    CHECK(!close.spot.docked);
    CHECK_EQ(close.spot.x, 800 - 64 - 20);

    const auto dwell = burndot::plan_rest(work, 800 - 64 - 40, 80, 64, 1000);
    CHECK(dwell.action == burndot::RestAction::Snap);
    CHECK(dwell.spot.docked);
    CHECK(dwell.spot.edge == burndot::ScreenEdge::Right);
    CHECK_EQ(dwell.spot.x, 800 - 64);
    CHECK_EQ(dwell.spot.y, 80);

    const auto outside = burndot::plan_rest(work, 800 - 64 + 41, 80, 64, 0);
    CHECK(outside.action == burndot::RestAction::Wait);
    CHECK_EQ(outside.spot.x, 800 - 64);
}

TEST(launch_restores_a_free_position_and_docks_only_near_an_edge) {
    const burndot::WorkArea work{0, 0, 800, 600};
    const auto floating = burndot::restore_ball(work, 300, 220, 64);
    CHECK(!floating.docked);
    CHECK_EQ(floating.x, 300);
    CHECK_EQ(floating.y, 220);

    const auto parked = burndot::restore_ball(work, 800 - 64, 40, 64);
    CHECK(parked.docked);
    CHECK_EQ(parked.x, 800 - 64);
    CHECK_EQ(parked.y, 40);

    const auto off = burndot::restore_ball(work, -80, 900, 64);
    CHECK(off.docked);
    CHECK_EQ(off.x, 0);
    CHECK_EQ(off.y, 600 - 64);

    CHECK(!burndot::auto_hide_allowed(false, false, false, false));
    CHECK(burndot::auto_hide_allowed(true, false, false, false));
    CHECK(!burndot::auto_hide_allowed(true, true, false, false));
    CHECK(!burndot::auto_hide_allowed(true, false, true, false));
    CHECK(!burndot::auto_hide_allowed(true, false, false, true));
    CHECK_EQ(burndot::ball_opacity(60, true, true), 100);
    CHECK_EQ(burndot::ball_opacity(60, false, true), 60);
    CHECK_EQ(burndot::ball_opacity(60, false, false), 100);
    CHECK_EQ(burndot::ball_opacity(10, false, true), 40);
    CHECK_EQ(burndot::ball_opacity(130, false, true), 100);
}

TEST(missing_home_does_not_search_and_missing_folders_are_listed) {
    burndot::DiscoverOptions empty;
    empty.set_loaded(burndot::Source::Codex, true);
    empty.set_loaded(burndot::Source::Grok, true);
    auto none = burndot::discover_logs(empty);
    CHECK(none.files.empty());
    CHECK(none.home_missing);
    CHECK(none.searched.empty());

    burndot::DiscoverOptions missing;
    missing.home = "/tmp/burndot-missing-home-not-created";
    auto found = burndot::discover_logs(missing);
    CHECK(found.files.empty());
    CHECK(!found.home_missing);
    CHECK(found.searched.size() >= 3u);
    bool saw_claude = false;
    for (const auto& dir : found.searched) {
        CHECK(!dir.exists);
        CHECK_EQ(dir.files, 0);
        if (dir.source == burndot::Source::Claude && dir.path.find(".claude") != std::string::npos)
            saw_claude = true;
        CHECK(dir.path.find("/tmp/burndot-missing-home-not-created") != std::string::npos);
    }
    CHECK(saw_claude);

    burndot::LoadOptions load;
    load.discover = missing;
    load.use_cache = false;
    auto loaded = burndot::load_usage(load);
    CHECK(loaded.records.empty());
    CHECK(loaded.scan.sources[0].files == 0);
    CHECK(loaded.scan.sources[0].note == burndot::SourceNote::NoLogsFound);
    const std::string diagnose = burndot::format_diagnose(loaded.scan, loaded.warnings, "en");
    CHECK(diagnose.find("No Claude logs found at ") != std::string::npos);
    // The note is made in the language the text is shown in, not the one the scan ran with.
    const std::string zh = burndot::format_diagnose(loaded.scan, loaded.warnings, "zh");
    CHECK(zh.find(std::string(burndot::tr("zh", "noWord")) + " " + burndot::tr("zh", "claude")) != std::string::npos);
    CHECK(!loaded.scan.wrote_cache);
}

TEST(the_top_edge_snaps_and_half_hides_and_the_bottom_does_not) {
    const burndot::WorkArea work{0, 0, 800, 600};
    const auto top = burndot::plan_rest(work, 360, 12, 64, 1000);
    CHECK(top.action == burndot::RestAction::Snap);
    CHECK(top.spot.docked);
    CHECK(top.spot.edge == burndot::ScreenEdge::Top);
    CHECK_EQ(top.spot.y, 0);
    CHECK_EQ(top.spot.x, 360);
    const auto hidden = burndot::half_hide_ball(work, top.spot, 64);
    CHECK_EQ(hidden.y, -(64 - 32));
    CHECK_EQ(hidden.x, 360);

    // A saved right-edge ball stays on the right even when it is also near the top.
    const auto side = burndot::restore_ball(work, 800 - 64, 10, 64);
    CHECK(side.docked);
    CHECK(side.edge == burndot::ScreenEdge::Right);
    CHECK_EQ(side.x, 800 - 64);
    CHECK_EQ(side.y, 10);

    // A saved free position from 0.3.0 is still free.
    const auto floating = burndot::restore_ball(work, 300, 220, 64);
    CHECK(!floating.docked);
    CHECK_EQ(floating.x, 300);
    CHECK_EQ(floating.y, 220);

    // The bottom edge is not a dock.
    const auto bottom = burndot::plan_rest(work, 360, 600 - 64 - 8, 64, 1000);
    CHECK(bottom.action == burndot::RestAction::Stay);
    CHECK(!bottom.spot.docked);

    const auto launched = burndot::default_ball(work, 64);
    CHECK(launched.edge == burndot::ScreenEdge::Right);
}

TEST(the_panel_layout_fits_and_does_not_overlap) {
    burndot::PanelModel model;
    for (int i = 0; i < burndot::kSourceCount; ++i) {
        burndot::PanelModelRow row;
        row.source = static_cast<burndot::Source>(i);
        row.status = burndot::SourceStatus::Ok;
        row.show_numbers = true;
        row.tokens = 1000 * (i + 1);
        model.rows.push_back(row);
    }
    // The header and period controls, one row per source, then Sources.
    std::vector<int> expected = {2, 3, 4, 10, 11, 12, 16};
    for (int i = 0; i < burndot::kSourceCount; ++i) expected.push_back(kRow + i);
    expected.push_back(30);
    // With every source in use, the full card (chart included) fits in 700 DIPs for ten sources; each
    // further source adds one 30-DIP row.
    const int full_at = 700 + 30 * std::max(0, burndot::kSourceCount - 10);
    for (int avail = 420; avail <= full_at + 20; avail += 20) {
        for (int expanded : {-1, 0, 4}) {
            const auto layout = burndot::layout_panel(model, expanded, avail);
            CHECK(layout.height <= avail);
            CHECK(layout.width == 400);
            CHECK(layout.rows.size() == static_cast<std::size_t>(burndot::kSourceCount));
            if (expanded >= 0) {
                CHECK(layout.rows[static_cast<std::size_t>(expanded)].h > layout.row_height);
                const int other = expanded == 0 ? 1 : 0;
                CHECK_EQ(layout.rows[static_cast<std::size_t>(other)].h, layout.row_height);
            }
            if (!layout.scroll_rows) {
                for (const auto& box : layout.focus) CHECK(box.rect.inside(layout.width, layout.height));
                for (std::size_t i = 0; i < layout.focus.size(); ++i) {
                    for (std::size_t j = i + 1; j < layout.focus.size(); ++j) {
                        CHECK(!layout.focus[i].rect.overlaps(layout.focus[j].rect));
                    }
                }
            } else {
                CHECK(layout.row_viewport.inside(layout.width, layout.height));
                CHECK(layout.row_content_height > layout.row_viewport.h);
                for (std::size_t i = 0; i < layout.rows.size(); ++i) {
                    CHECK_EQ(layout.rows[i].x, 16);
                    if (i > 0) CHECK_EQ(layout.rows[i].y, layout.rows[i - 1].bottom());
                }
            }
            if (avail >= full_at && expanded < 0) {
                CHECK(layout.compact == burndot::CompactLevel::Full);
                CHECK(layout.show_chart);
                CHECK_EQ(layout.focus.size(), expected.size());
                for (std::size_t i = 0; i < layout.focus.size(); ++i) CHECK_EQ(layout.focus[i].id, expected[i]);
            }
            if (avail < 500) CHECK(layout.compact != burndot::CompactLevel::Full);
        }
    }
}

TEST(the_no_usage_line_has_its_own_space_above_the_rows) {
    burndot::PanelModel model;
    for (int i = 0; i < burndot::kSourceCount; ++i) {
        burndot::PanelModelRow row;
        row.source = static_cast<burndot::Source>(i);
        row.status = burndot::SourceStatus::Ok;
        model.rows.push_back(row);
    }
    // Room for every source at full height, so both cards use the same layout level.
    const int avail = 2000;
    const auto plain = burndot::layout_panel(model, -1, avail);
    CHECK_EQ(plain.no_usage.h, 0);
    model.show_no_usage = true;
    const auto quiet = burndot::layout_panel(model, -1, avail);
    CHECK(quiet.compact == plain.compact);
    CHECK(quiet.no_usage.h > 0);
    CHECK(quiet.no_usage.inside(quiet.width, quiet.height));
    CHECK(quiet.no_usage.bottom() + 8 <= quiet.rows[0].y);
    CHECK_EQ(quiet.rows[0].y - plain.rows[0].y, quiet.height - plain.height);
}

namespace {
burndot::PanelModel five_rows(std::initializer_list<std::int64_t> tokens) {
    burndot::PanelModel model;
    int i = 0;
    for (const auto t : tokens) {
        burndot::PanelModelRow row;
        row.source = static_cast<burndot::Source>(i++);
        row.status = burndot::SourceStatus::Ok;
        row.show_numbers = true;
        row.tokens = t;
        model.rows.push_back(row);
    }
    return model;
}

int focus_index(const burndot::PanelLayout& layout, int id) {
    for (std::size_t i = 0; i < layout.focus.size(); ++i)
        if (layout.focus[i].id == id) return static_cast<int>(i);
    return -1;
}
}  // namespace

TEST(inactive_sources_fold_into_one_row_that_opens) {
    const int inactive = static_cast<int>(burndot::PanelHit::Inactive);
    auto model = five_rows({500, 0, 0, 20, 0});
    const auto closed = burndot::layout_panel(model, -1, 900);
    CHECK_EQ(closed.inactive_count, 3);
    CHECK(!closed.inactive_open);
    CHECK_EQ(closed.row_order.size(), 3u);
    CHECK_EQ(closed.row_order[0], kRow);
    CHECK_EQ(closed.row_order[1], kRow + 3);
    CHECK_EQ(closed.row_order[2], inactive);
    CHECK_EQ(closed.rows[1].h, 0);
    CHECK_EQ(closed.rows[2].h, 0);
    CHECK_EQ(closed.rows[4].h, 0);
    CHECK_EQ(closed.inactive.h, closed.row_height);
    CHECK_EQ(closed.inactive.y, closed.rows[3].bottom());
    CHECK(focus_index(closed, kRow + 2) < 0);
    CHECK(focus_index(closed, kRow + 3) < focus_index(closed, inactive));
    CHECK(focus_index(closed, inactive) < focus_index(closed, static_cast<int>(burndot::PanelHit::Details)));

    const auto open = burndot::layout_panel(model, -1, 900, true);
    CHECK(open.inactive_open);
    const std::vector<int> order{kRow, kRow + 3, inactive, kRow + 1, kRow + 2, kRow + 4};
    CHECK(open.row_order == order);
    CHECK_EQ(open.rows[1].y, open.inactive.bottom());
    CHECK_EQ(open.rows[4].y, open.rows[2].bottom());
    CHECK_EQ(open.height - closed.height, 3 * open.row_height);
    for (std::size_t i = 0; i + 1 < order.size(); ++i)
        CHECK(focus_index(open, order[i]) + 1 == focus_index(open, order[i + 1]));

    // An inactive row can still be expanded once it is listed.
    const auto expanded = burndot::layout_panel(model, 2, 900, true);
    CHECK_EQ(expanded.rows[2].h, expanded.row_height + expanded.row_extra);
    // A folded row stays hidden even if it was the expanded one.
    CHECK_EQ(burndot::layout_panel(model, 2, 900).rows[2].h, 0);
}

TEST(with_no_usage_every_source_is_listed_and_there_is_no_inactive_row) {
    auto model = five_rows({0, 0, 0, 0, 0});
    model.show_no_usage = true;
    const auto layout = burndot::layout_panel(model, -1, 900, true);
    CHECK_EQ(layout.inactive_count, 0);
    CHECK_EQ(layout.inactive.h, 0);
    CHECK_EQ(layout.row_order.size(), 5u);
    CHECK_EQ(layout.share.h, 0);
    CHECK_EQ(layout.share_label.h, 0);
    CHECK(focus_index(layout, static_cast<int>(burndot::PanelHit::Inactive)) < 0);

    auto all = five_rows({1, 2, 3, 4, 5});
    const auto busy = burndot::layout_panel(all, -1, 900);
    CHECK_EQ(busy.inactive_count, 0);
    CHECK_EQ(busy.share.h, 8);
    CHECK(busy.share_label.bottom() <= busy.share.y);
    CHECK(busy.subtotal.bottom() <= busy.share_label.y);
    CHECK(busy.share.bottom() < busy.rows[0].y);
}

TEST(scrolling_rows_include_the_inactive_row_in_order) {
    auto model = five_rows({500, 0, 0, 20, 0});
    const auto layout = burndot::layout_panel(model, 0, 300, true);
    CHECK(layout.scroll_rows);
    CHECK(layout.height <= 300);
    CHECK(layout.row_viewport.inside(layout.width, layout.height));
    CHECK(layout.row_content_height > layout.row_viewport.h);
    CHECK_EQ(layout.row_order.size(), 6u);
    int y = 0;
    for (const int id : layout.row_order) {
        const auto& rect = id == static_cast<int>(burndot::PanelHit::Inactive)
                               ? layout.inactive
                               : layout.rows[static_cast<std::size_t>(id - kRow)];
        CHECK_EQ(rect.y, y);
        y = rect.bottom();
    }
    CHECK_EQ(y, layout.row_content_height);
    for (const auto& box : layout.focus) {
        CHECK(box.id < kRow || box.id >= kRow + burndot::kSourceCount);
        CHECK(box.id != static_cast<int>(burndot::PanelHit::Inactive));
    }
}

TEST(the_card_header_controls_and_columns_do_not_overlap) {
    const auto layout = burndot::layout_panel(five_rows({5, 4, 3, 2, 1}), -1, 900);
    const auto at = [&](burndot::PanelHit id) {
        return layout.focus[static_cast<std::size_t>(focus_index(layout, static_cast<int>(id)))].rect;
    };
    const auto more = at(burndot::PanelHit::RangeMore);
    CHECK_EQ(at(burndot::PanelHit::RangeToday).x, layout.periods.x);
    CHECK_EQ(more.right(), layout.periods.right());
    CHECK_EQ(at(burndot::PanelHit::RangeWeek).x, at(burndot::PanelHit::RangeToday).right());
    CHECK_EQ(more.x, at(burndot::PanelHit::RangeMonth).right());
    // The total's line has no control: the cost mode moved to Settings.
    for (const auto& box : layout.focus) CHECK(!box.rect.overlaps(layout.total));
    CHECK(layout.periods.bottom() <= layout.total.y);
    CHECK(layout.header.bottom() <= layout.periods.y);
    const auto details = at(burndot::PanelHit::Details);
    CHECK_EQ(details.y, layout.footer.y);
    CHECK_EQ(details.right(), layout.footer.right());
    CHECK(layout.chart.bottom() <= layout.footer.y);
    CHECK_EQ(layout.bars.size(), 14u);
    CHECK_EQ(layout.bars.front().rect.x, layout.chart.x);
    CHECK_EQ(layout.bars.back().rect.right(), layout.chart.right());

    const auto c = burndot::row_columns(368);
    CHECK(c.dot + 8 <= c.name);
    CHECK(c.name < c.name_end);
    // Room between columns for "100%", "999.9M" and "$9999.99".
    CHECK(c.share_right - c.name_end >= 34);
    CHECK(c.tokens_right - c.share_right >= 48);
    CHECK(c.cost_right - c.tokens_right >= 64);
    CHECK(c.cost_right <= c.chevron);
    CHECK_EQ(c.chevron + 10, 368);
}

namespace {
// Two rings whose rectangles are 2 DIPs apart touch at most, even with the 2 DIP high-contrast stroke.
bool rings_apart(const burndot::DipRect& a, const burndot::DipRect& b) {
    return a.right() + 2 <= b.x || b.right() + 2 <= a.x || a.bottom() + 2 <= b.y || b.bottom() + 2 <= a.y;
}
}  // namespace

TEST(hover_and_focus_rings_of_neighbours_never_overlap) {
    using burndot::PanelHit;
    const int segments[] = {static_cast<int>(PanelHit::RangeToday), static_cast<int>(PanelHit::RangeWeek),
                            static_cast<int>(PanelHit::RangeMonth), static_cast<int>(PanelHit::RangeMore)};
    struct Variant {
        bool some_inactive;  // Two sources without usage fold into "Inactive (2)".
        int expanded;
        int avail;
        bool inactive_open;
    };
    // Full, expanded, the Inactive row closed and open, no chart, short rows and scrolling rows.
    const Variant variants[] = {{false, -1, 900, false}, {false, 0, 900, false}, {true, -1, 900, false},
                                {true, 0, 900, true},    {false, 4, 640, false}, {false, 0, 560, false},
                                {true, 0, 300, true},    {false, 4, 420, false}};
    int scrolling = 0;
    for (const auto& v : variants) {
        const auto model = v.some_inactive ? five_rows({500, 0, 0, 20, 0}) : five_rows({5, 4, 3, 2, 1});
        const auto layout = burndot::layout_panel(model, v.expanded, v.avail, v.inactive_open);
        // Every control's ring as it is drawn; scrolling rows shifted and clipped as the window does.
        std::vector<burndot::PanelBox> rings;
        for (const auto& box : layout.focus) rings.push_back({box.id, burndot::control_ring(layout, box.id, box.rect)});
        for (const auto& bar : layout.bars) rings.push_back({bar.id, burndot::control_ring(layout, bar.id, bar.rect)});
        if (layout.scroll_rows) {
            ++scrolling;
            const auto& view = layout.row_viewport;
            for (const int offset : {0, 7, layout.row_content_height - view.h}) {
                for (const int id : layout.row_order) {
                    auto r = id == static_cast<int>(PanelHit::Inactive)
                                 ? layout.inactive
                                 : layout.rows[static_cast<std::size_t>(id - static_cast<int>(PanelHit::RowBase))];
                    r.y += view.y - offset;
                    const int bottom = std::min(r.bottom(), view.bottom());
                    r.y = std::max(r.y, view.y);
                    r.h = std::max(0, bottom - r.y);
                    if (r.h == 0) continue;
                    const auto ring = burndot::control_ring(layout, id, r);
                    CHECK(ring.y >= view.y && ring.bottom() <= view.bottom());
                    // The scroll bar's slot starts 2 DIPs right of the viewport; its ring 1 DIP inside it.
                    CHECK(ring.right() + 2 <= view.right() + 2 + 1);
                    if (offset == 0) rings.push_back({id, ring});
                }
            }
        }
        // Inside the card, with room for the stroke.
        for (const auto& ring : rings) {
            CHECK(ring.rect.w > 0 && ring.rect.h > 0);
            CHECK(ring.rect.x >= 2 && ring.rect.y >= 2);
            CHECK(ring.rect.right() + 2 <= layout.width && ring.rect.bottom() + 2 <= layout.height);
        }
        for (std::size_t i = 0; i < rings.size(); ++i)
            for (std::size_t j = i + 1; j < rings.size(); ++j) CHECK(rings_apart(rings[i].rect, rings[j].rect));

        // Each segment's ring stays in its own slot, except that the outer two reach into the padding;
        // labels start kRingAir inside the ring.
        for (std::size_t i = 0; i < 4; ++i) {
            const auto slot = layout.focus[static_cast<std::size_t>(focus_index(layout, segments[i]))].rect;
            const auto ring = burndot::control_ring(layout, segments[i], slot);
            CHECK(ring.y > slot.y && ring.bottom() < slot.bottom());
            CHECK(i == 0 ? ring.x == slot.x - burndot::kRingAir : ring.x > slot.x);
            CHECK(i == 3 ? ring.right() == slot.right() + burndot::kRingAir : ring.right() < slot.right());
            const int label = burndot::period_label_left(layout, segments[i], slot);
            CHECK_EQ(label, ring.x + burndot::kRingAir);
            CHECK(label >= slot.x);
        }
        CHECK_EQ(
            burndot::period_label_left(layout, segments[0],
                                       layout.focus[static_cast<std::size_t>(focus_index(layout, segments[0]))].rect),
            layout.periods.x);
        // Rows: the ring clears the colour dot at the row's left edge by kRingAir.
        for (const auto& box : layout.focus) {
            if (box.id < static_cast<int>(PanelHit::RowBase) ||
                box.id >= static_cast<int>(PanelHit::RowBase) + burndot::kSourceCount)
                continue;
            CHECK_EQ(burndot::control_ring(layout, box.id, box.rect).x + burndot::kRingAir, box.rect.x);
        }
    }
    CHECK(scrolling >= 2);
}

// Issue #180: the tip for the hovered bar sits on the chart title's line beside the title, clear of the
// title and of every bar, and stays inside the chart.
TEST(the_chart_tip_sits_beside_the_title_and_clear_of_the_bars) {
    const auto layout = burndot::layout_panel(five_rows({5, 4, 3, 2, 1}), -1, 900);
    CHECK(layout.show_chart);
    CHECK_EQ(layout.bars.size(), static_cast<std::size_t>(14));
    for (const int title_w : {0, 90, 130}) {
        for (const int tip_w : {60, 150, 200}) {
            const auto tip = burndot::chart_tip(layout, title_w, tip_w);
            const burndot::DipRect title{layout.chart.x, layout.chart.y, title_w, burndot::kChartTipHeight};
            CHECK(!tip.overlaps(title));
            CHECK(tip.x >= layout.chart.x + title_w + burndot::kChartTipGap);
            CHECK_EQ(tip.right(), layout.chart.right());
            CHECK_EQ(tip.w, tip_w);
            CHECK(tip.y >= layout.chart.y && tip.bottom() <= layout.chart.bottom());
            for (const auto& bar : layout.bars) CHECK(!tip.overlaps(bar.rect));
        }
    }
    // A tip too wide to fit beside the title starts at the chart's left edge and stays inside the chart.
    const auto wide = burndot::chart_tip(layout, 130, 1000);
    CHECK_EQ(wide.x, layout.chart.x);
    CHECK_EQ(wide.w, layout.chart.w);
    for (const auto& bar : layout.bars) CHECK(!wide.overlaps(bar.rect));
}

TEST(pick_monitor_uses_the_saved_point_and_filter_zones_prefers_prefixes) {
    const std::vector<burndot::WorkArea> areas{{0, 0, 1920, 1080}, {1920, 0, 3440, 1440}};
    CHECK_EQ(burndot::pick_monitor(2000, 40, areas), 1);
    CHECK_EQ(burndot::pick_monitor(10, 10, areas), 0);
    CHECK_EQ(burndot::pick_monitor(-5, 10, areas), -1);
    CHECK_EQ(burndot::pick_monitor(0, 0, {}), -1);

    const std::vector<std::string> names{
        "System (follows Windows)", "UTC", "UTC+8", "Asia/Shanghai", "Europe/London", "America/North_Dakota/New_Salem"};
    const auto shang = burndot::filter_zones("shang", names);
    CHECK(!shang.empty());
    CHECK_EQ(shang[0], "Asia/Shanghai");
    const auto asia = burndot::filter_zones("asia", names);
    CHECK_EQ(asia[0], "Asia/Shanghai");
    const auto utc = burndot::filter_zones("utc", names);
    CHECK(utc.size() >= 2);
    CHECK_EQ(utc[0], "UTC");
    CHECK_EQ(utc[1], "UTC+8");
    const auto all = burndot::filter_zones("", names);
    CHECK_EQ(all[0], "System (follows Windows)");
    CHECK_EQ(all.size(), names.size());
}

TEST(an_edge_shared_with_another_monitor_is_not_a_dock) {
    const burndot::WorkArea main{0, 0, 1920, 1040};
    const burndot::MonitorRects left_neighbor{{-1920, 0, 0, 1080}};
    const int size = 64;
    // Near the shared left edge: no snap, the ball stays where it was dropped.
    const auto shared = burndot::plan_rest(main, left_neighbor, 10, 400, size, burndot::kSnapDwellMs);
    CHECK(shared.action == burndot::RestAction::Stay);
    CHECK(!shared.spot.docked);
    CHECK_EQ(shared.spot.x, 10);
    // The outer right edge still docks, and so does the top edge in the shared left corner.
    const auto outer = burndot::plan_rest(main, left_neighbor, 1920 - size - 10, 400, size, burndot::kSnapDwellMs);
    CHECK(outer.action == burndot::RestAction::Snap);
    CHECK(outer.spot.edge == burndot::ScreenEdge::Right);
    const auto corner = burndot::plan_rest(main, left_neighbor, 5, 20, size, burndot::kSnapDwellMs);
    CHECK(corner.action == burndot::RestAction::Snap);
    CHECK(corner.spot.edge == burndot::ScreenEdge::Top);
    // Without other monitors nothing changes.
    const auto alone = burndot::plan_rest(main, 10, 400, size, burndot::kSnapDwellMs);
    CHECK(alone.action == burndot::RestAction::Snap);
    CHECK(alone.spot.edge == burndot::ScreenEdge::Left);
}

TEST(a_shorter_neighbor_blocks_only_the_part_of_the_edge_it_touches) {
    const burndot::WorkArea main{0, 0, 1920, 1040};
    const burndot::MonitorRects upper_left{{-1280, 0, 0, 500}};
    const int size = 64;
    const auto blocked = burndot::plan_rest(main, upper_left, 10, 100, size, burndot::kSnapDwellMs);
    CHECK(blocked.action == burndot::RestAction::Stay);
    const auto free = burndot::plan_rest(main, upper_left, 10, 700, size, burndot::kSnapDwellMs);
    CHECK(free.action == burndot::RestAction::Snap);
    CHECK(free.spot.edge == burndot::ScreenEdge::Left);
    CHECK(!burndot::hidden_half_reaches_other_monitor(main, free.spot, size, upper_left));
}

TEST(restore_and_default_avoid_a_shared_edge) {
    const burndot::WorkArea main{0, 0, 1920, 1040};
    const int size = 64;
    const burndot::MonitorRects left_neighbor{{-1920, 0, 0, 1080}};
    const auto restored = burndot::restore_ball(main, left_neighbor, 0, 400, size);
    CHECK(!restored.docked);
    CHECK(burndot::restore_ball(main, 0, 400, size).docked);

    const burndot::MonitorRects right_neighbor{{1920, 0, 3840, 1080}};
    const auto moved = burndot::default_ball(main, right_neighbor, size);
    CHECK(moved.docked);
    CHECK(moved.edge == burndot::ScreenEdge::Left);
    CHECK_EQ(moved.x, 0);

    const burndot::MonitorRects both{{-1920, 0, 0, 1080}, {1920, 0, 3840, 1080}};
    const auto boxed = burndot::default_ball(main, both, size);
    CHECK(!boxed.docked);
    CHECK_EQ(boxed.x, burndot::default_ball(main, size).x);
    CHECK_EQ(boxed.y, burndot::default_ball(main, size).y);
}

TEST(the_card_keeps_one_height_across_periods) {
    // Today: one source and an inactive group. Month: every source, a notice.
    auto today = five_rows({500, 0, 0, 0, 0});
    auto month = five_rows({500, 400, 300, 200, 100});
    month.notices.push_back({});
    const int avail = 900;
    const int stable = burndot::stable_card_height(
        {burndot::layout_panel(today, -1, avail).height, burndot::layout_panel(month, -1, avail).height}, avail);
    CHECK_EQ(stable, std::min(burndot::layout_panel(month, -1, avail).height, burndot::kCardMaxHeight));
    CHECK(burndot::layout_panel(today, -1, avail).height < stable);

    const auto a = burndot::layout_panel(today, -1, avail, false, stable);
    const auto b = burndot::layout_panel(month, -1, avail, false, stable);
    CHECK_EQ(a.height, stable);
    CHECK_EQ(b.height, stable);
    // The tabs, the totals and the top of the rows do not move; the footer stays at the bottom.
    CHECK_EQ(a.periods.y, b.periods.y);
    CHECK_EQ(a.total.y, b.total.y);
    CHECK_EQ(a.footer.bottom(), b.footer.bottom());
    CHECK(a.show_chart && b.show_chart);
    for (const auto& layout : {a, b}) {
        if (layout.scroll_rows) continue;
        for (const auto& box : layout.focus) CHECK(box.rect.inside(layout.width, layout.height));
        for (std::size_t i = 0; i < layout.focus.size(); ++i)
            for (std::size_t j = i + 1; j < layout.focus.size(); ++j)
                CHECK(!layout.focus[i].rect.overlaps(layout.focus[j].rect));
    }

    // Expanding a row grows the scrolling content, not the card, and the chart stays.
    const auto open = burndot::layout_panel(month, 0, avail, false, stable);
    CHECK_EQ(open.height, stable);
    CHECK(open.scroll_rows);
    CHECK(open.show_chart);
    CHECK(open.row_content_height > open.row_viewport.h);
    CHECK_EQ(open.periods.y, b.periods.y);
    CHECK(open.row_viewport.inside(open.width, open.height));
    // The viewport ends on a row edge or between the open row's lines, never through a line.
    bool on_edge = false;
    for (std::size_t i = 0; i < open.rows.size(); ++i) {
        const auto& r = open.rows[i];
        if (r.h == 0) continue;
        if (r.bottom() == open.row_viewport.h) on_edge = true;
        if (static_cast<int>(i) == 0)
            for (int line = r.y + open.row_height + 2 + 14; line <= r.bottom(); line += 14)
                if (line == open.row_viewport.h) on_edge = true;
    }
    CHECK(on_edge);

    // The cap: never taller than 560 DIPs or the screen.
    CHECK_EQ(burndot::stable_card_height({900, 300}, 2000), burndot::kCardMaxHeight);
    CHECK_EQ(burndot::stable_card_height({900, 300}, 450), 450);
    for (int short_screen : {300, 420, 480}) {
        const auto fit = burndot::layout_panel(month, 0, short_screen, false, stable);
        CHECK(fit.height <= std::max(short_screen, 200));
    }
}
