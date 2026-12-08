#include "test_runner.hpp"

#include "burndot/control_kit.hpp"

#include <array>

namespace {
using burndot::KitEffect;
using burndot::KitKey;
using burndot::KitKeyResult;
using burndot::KitKind;
using burndot::KitRange;

constexpr std::array<KitKey, 10> kAllKeys{KitKey::Left,   KitKey::Right,    KitKey::Up,    KitKey::Down,
                                          KitKey::Home,   KitKey::End,      KitKey::PageUp, KitKey::PageDown,
                                          KitKey::Space,  KitKey::Enter};

bool is(KitKeyResult result, KitEffect effect, int value = 0) {
    return result.effect == effect && result.value == value;
}

TEST(kit_snap_keeps_values_on_steps_and_max_reachable) {
    const KitRange opacity{40, 100, 5};
    CHECK_EQ(burndot::kit_snap(opacity, 70), 70);
    CHECK_EQ(burndot::kit_snap(opacity, 72), 70);
    CHECK_EQ(burndot::kit_snap(opacity, 73), 75);
    CHECK_EQ(burndot::kit_snap(opacity, 10), 40);
    CHECK_EQ(burndot::kit_snap(opacity, 400), 100);
    // max is reachable even off the step grid.
    const KitRange odd{0, 7, 5};
    CHECK_EQ(burndot::kit_snap(odd, 7), 5);
    CHECK_EQ(burndot::kit_snap(odd, 8), 5);
    // A zero step behaves as 1; an inverted range collapses to min.
    CHECK_EQ(burndot::kit_snap({0, 10, 0}, 3), 3);
    CHECK_EQ(burndot::kit_snap({10, 0, 5}, 3), 10);
}

TEST(kit_toggle_keys) {
    CHECK(is(burndot::kit_key(KitKind::Toggle, 0, 0, {}, KitKey::Space), KitEffect::Change, 1));
    CHECK(is(burndot::kit_key(KitKind::Toggle, 1, 0, {}, KitKey::Enter), KitEffect::Change, 0));
    CHECK(is(burndot::kit_key(KitKind::Toggle, 1, 0, {}, KitKey::Left), KitEffect::Change, 0));
    CHECK(is(burndot::kit_key(KitKind::Toggle, 0, 0, {}, KitKey::Right), KitEffect::Change, 1));
    CHECK(is(burndot::kit_key(KitKind::Toggle, 1, 0, {}, KitKey::Right), KitEffect::None));
    CHECK(is(burndot::kit_key(KitKind::Toggle, 0, 0, {}, KitKey::Down), KitEffect::None));
}

TEST(kit_segmented_keys_stop_at_the_ends) {
    CHECK(is(burndot::kit_key(KitKind::Segmented, 1, 3, {}, KitKey::Right), KitEffect::Change, 2));
    CHECK(is(burndot::kit_key(KitKind::Segmented, 2, 3, {}, KitKey::Right), KitEffect::None));
    CHECK(is(burndot::kit_key(KitKind::Segmented, 0, 3, {}, KitKey::Left), KitEffect::None));
    CHECK(is(burndot::kit_key(KitKind::Segmented, 1, 3, {}, KitKey::Up), KitEffect::Change, 0));
    CHECK(is(burndot::kit_key(KitKind::Segmented, 0, 3, {}, KitKey::End), KitEffect::Change, 2));
    CHECK(is(burndot::kit_key(KitKind::Segmented, 2, 3, {}, KitKey::Home), KitEffect::Change, 0));
    CHECK(is(burndot::kit_key(KitKind::Segmented, 0, 3, {}, KitKey::Space), KitEffect::None));
    CHECK(is(burndot::kit_key(KitKind::Segmented, 0, 0, {}, KitKey::Right), KitEffect::None));
}

TEST(kit_menu_button_only_opens_its_list) {
    for (const auto key : kAllKeys) {
        const auto result = burndot::kit_key(KitKind::MenuButton, 1, 3, {}, key);
        const bool opens = key == KitKey::Space || key == KitKey::Enter || key == KitKey::Down || key == KitKey::Up;
        CHECK(is(result, opens ? KitEffect::OpenMenu : KitEffect::None));
    }
}

TEST(kit_slider_keys_move_by_steps) {
    const KitRange opacity{40, 100, 5};
    CHECK(is(burndot::kit_key(KitKind::Slider, 70, 0, opacity, KitKey::Right), KitEffect::Change, 75));
    CHECK(is(burndot::kit_key(KitKind::Slider, 70, 0, opacity, KitKey::Up), KitEffect::Change, 75));
    CHECK(is(burndot::kit_key(KitKind::Slider, 70, 0, opacity, KitKey::Left), KitEffect::Change, 65));
    CHECK(is(burndot::kit_key(KitKind::Slider, 70, 0, opacity, KitKey::PageUp), KitEffect::Change, 80));
    CHECK(is(burndot::kit_key(KitKind::Slider, 70, 0, opacity, KitKey::PageDown), KitEffect::Change, 60));
    CHECK(is(burndot::kit_key(KitKind::Slider, 70, 0, opacity, KitKey::Home), KitEffect::Change, 40));
    CHECK(is(burndot::kit_key(KitKind::Slider, 70, 0, opacity, KitKey::End), KitEffect::Change, 100));
    CHECK(is(burndot::kit_key(KitKind::Slider, 100, 0, opacity, KitKey::Right), KitEffect::None));
    CHECK(is(burndot::kit_key(KitKind::Slider, 40, 0, opacity, KitKey::PageDown), KitEffect::None));
    CHECK(is(burndot::kit_key(KitKind::Slider, 70, 0, opacity, KitKey::Space), KitEffect::None));
    // Off the grid: the next step up reaches max, never past it.
    CHECK(is(burndot::kit_key(KitKind::Slider, 5, 0, {0, 7, 5}, KitKey::Right), KitEffect::Change, 7));
    CHECK(is(burndot::kit_key(KitKind::Slider, 7, 0, {0, 7, 5}, KitKey::Left), KitEffect::Change, 0));
}

TEST(kit_nav_items_and_tiles_move_and_choose) {
    for (const auto kind : {KitKind::NavItem, KitKind::Tile}) {
        CHECK(is(burndot::kit_key(kind, 0, 0, {}, KitKey::Down), KitEffect::MoveFocus, 1));
        CHECK(is(burndot::kit_key(kind, 0, 0, {}, KitKey::Right), KitEffect::MoveFocus, 1));
        CHECK(is(burndot::kit_key(kind, 0, 0, {}, KitKey::Up), KitEffect::MoveFocus, -1));
        CHECK(is(burndot::kit_key(kind, 0, 0, {}, KitKey::Home), KitEffect::MoveFocus, burndot::kFirstInGroup));
        CHECK(is(burndot::kit_key(kind, 0, 0, {}, KitKey::End), KitEffect::MoveFocus, burndot::kLastInGroup));
        CHECK(is(burndot::kit_key(kind, 0, 0, {}, KitKey::Enter), KitEffect::Activate));
        CHECK(is(burndot::kit_key(kind, 0, 0, {}, KitKey::PageUp), KitEffect::None));
    }
}

TEST(kit_expander_keys) {
    CHECK(is(burndot::kit_key(KitKind::Expander, 0, 0, {}, KitKey::Space), KitEffect::Change, 1));
    CHECK(is(burndot::kit_key(KitKind::Expander, 1, 0, {}, KitKey::Enter), KitEffect::Change, 0));
    CHECK(is(burndot::kit_key(KitKind::Expander, 0, 0, {}, KitKey::Right), KitEffect::Change, 1));
    CHECK(is(burndot::kit_key(KitKind::Expander, 1, 0, {}, KitKey::Right), KitEffect::None));
    CHECK(is(burndot::kit_key(KitKind::Expander, 1, 0, {}, KitKey::Left), KitEffect::Change, 0));
    CHECK(is(burndot::kit_key(KitKind::Expander, 0, 0, {}, KitKey::Down), KitEffect::None));
}

TEST(kit_buttons_and_headers) {
    CHECK(is(burndot::kit_key(KitKind::Button, 0, 0, {}, KitKey::Space), KitEffect::Activate));
    CHECK(is(burndot::kit_key(KitKind::Button, 0, 0, {}, KitKey::Enter), KitEffect::Activate));
    CHECK(is(burndot::kit_key(KitKind::Button, 0, 0, {}, KitKey::Down), KitEffect::None));
    for (const auto key : kAllKeys) CHECK(is(burndot::kit_key(KitKind::Header, 0, 0, {}, key), KitEffect::None));
    CHECK(!burndot::kit_focusable(KitKind::Header));
    CHECK(burndot::kit_focusable(KitKind::Slider));
}

TEST(kit_slider_geometry_round_trips) {
    const KitRange opacity{40, 100, 5};
    CHECK_NEAR(burndot::kit_slider_x(opacity, 40, 10, 120), 10.0, 1e-4);
    CHECK_NEAR(burndot::kit_slider_x(opacity, 100, 10, 120), 130.0, 1e-4);
    CHECK_NEAR(burndot::kit_slider_x(opacity, 70, 10, 120), 70.0, 1e-4);
    for (int value = 40; value <= 100; value += 5)
        CHECK_EQ(burndot::kit_slider_value(opacity, burndot::kit_slider_x(opacity, value, 10, 120), 10, 120), value);
    CHECK_EQ(burndot::kit_slider_value(opacity, -50, 10, 120), 40);
    CHECK_EQ(burndot::kit_slider_value(opacity, 500, 10, 120), 100);
    CHECK_EQ(burndot::kit_slider_value(opacity, 50, 10, 0), 40);
}

TEST(kit_segments_fill_the_box) {
    const burndot::DipRect box{10, 4, 100, 28};
    const auto three = burndot::kit_segments(box, 3);
    CHECK_EQ(three.size(), static_cast<std::size_t>(3));
    CHECK_EQ(three[0].x, 10);
    CHECK_EQ(three[0].w, 34);
    CHECK_EQ(three[1].w, 33);
    CHECK_EQ(three[2].right(), box.right());
    for (std::size_t i = 1; i < three.size(); ++i) CHECK_EQ(three[i].x, three[i - 1].right());
    CHECK(burndot::kit_segments(box, 0).empty());
    CHECK_EQ(burndot::kit_segment_at(box, 3, 10), 0);
    CHECK_EQ(burndot::kit_segment_at(box, 3, 43), 0);
    CHECK_EQ(burndot::kit_segment_at(box, 3, 44), 1);
    CHECK_EQ(burndot::kit_segment_at(box, 3, 109), 2);
    CHECK_EQ(burndot::kit_segment_at(box, 3, 110), -1);
    CHECK_EQ(burndot::kit_segment_at(box, 3, 9), -1);
}

TEST(kit_scroll_wheel_and_reveal) {
    burndot::KitScroll scroll;
    scroll.measure(300, 1000);
    CHECK_EQ(scroll.maximum(), 700);
    CHECK(scroll.wheel(-120));
    CHECK_EQ(scroll.offset, burndot::kWheelNotchDips);
    CHECK(scroll.wheel(120));
    CHECK_EQ(scroll.offset, 0);
    CHECK(!scroll.wheel(120));  // already at the top
    // Small touchpad deltas add up exactly to a notch.
    for (int i = 0; i < 4; ++i) scroll.wheel(-30);
    CHECK_EQ(scroll.offset, burndot::kWheelNotchDips);
    // Reversing drops the partial notch.
    scroll.wheel(-1);
    scroll.wheel(1);
    CHECK_EQ(scroll.offset, burndot::kWheelNotchDips);
    scroll.reveal(900, 40);
    CHECK_EQ(scroll.offset, 640);
    scroll.reveal(100, 40);
    CHECK_EQ(scroll.offset, 100);
    scroll.reveal(120, 40);  // already visible
    CHECK_EQ(scroll.offset, 100);
    scroll.reveal(500, 400);  // taller than the viewport: its top
    CHECK_EQ(scroll.offset, 500);
    scroll.measure(300, 400);  // content shrank: the offset follows
    CHECK_EQ(scroll.offset, 100);
}

TEST(kit_scroll_thumb) {
    burndot::KitScroll scroll;
    scroll.measure(300, 1200);
    CHECK_EQ(scroll.thumb_length(300), 75);
    CHECK_EQ(scroll.thumb_top(300), 0);
    scroll.scroll_by(900);
    CHECK_EQ(scroll.thumb_top(300), 225);
    CHECK_EQ(scroll.offset_for_thumb(300, 225), 900);
    CHECK_EQ(scroll.offset_for_thumb(300, 0), 0);
    CHECK_EQ(scroll.offset_for_thumb(300, 999), 900);
    scroll.measure(300, 100000);
    CHECK_EQ(scroll.thumb_length(300), burndot::kMinThumbDips);
    scroll.measure(300, 200);  // nothing to scroll
    CHECK_EQ(scroll.thumb_length(300), 300);
    CHECK_EQ(scroll.thumb_top(300), 0);
}

}  // namespace

#include "burndot/geometry.hpp"
#include "burndot/settings.hpp"

namespace {
TEST(settings_open_beside_the_ball_and_card) {
    const burndot::WorkArea work{0, 0, 1920, 1040};
    // Ball and card on the right: Settings opens on the left, its top level with them.
    auto placed = burndot::place_beside(work, {1400, 300, 460, 500}, 640, 520, 12);
    CHECK_EQ(placed.outer.x, 1400 - 12 - 640);
    CHECK_EQ(placed.outer.y, 300);
    // On the left: opens on the right.
    placed = burndot::place_beside(work, {20, 300, 460, 500}, 640, 520, 12);
    CHECK_EQ(placed.outer.x, 20 + 460 + 12);
    // Low on the screen: clamped up into the work area.
    placed = burndot::place_beside(work, {1400, 900, 64, 64}, 640, 520, 12);
    CHECK_EQ(placed.outer.y, 1040 - 520);
    // Less room on the right, but only the right fits.
    placed = burndot::place_beside({0, 0, 1300, 1040}, {200, 100, 300, 500}, 640, 520, 12);
    CHECK_EQ(placed.outer.x, 512);
    // Fits on neither side: centred.
    placed = burndot::place_beside({0, 0, 1000, 800}, {300, 100, 400, 500}, 640, 520, 12);
    CHECK_EQ(placed.outer.x, 180);
    CHECK_EQ(placed.outer.y, 140);
}

TEST(only_report_settings_rescan) {
    const burndot::Settings base;
    auto look = base;
    look.theme = "dark";
    look.skin = "pixel";
    look.ball_face = "todayTokens";
    look.opacity_percent = 40;
    look.always_on_top = false;
    CHECK(!burndot::settings_need_rescan(base, look));
    for (int i = 0; i < 6; ++i) {
        auto changed = base;
        if (i == 0) changed.cost_mode = "calculate";
        if (i == 1) changed.timezone = "UTC";
        if (i == 2) changed.start_of_week = "sunday";
        if (i == 3) changed.language = "zh";
        if (i == 4) changed.exclude_cn_holidays = true;
        // A source turned on must be read, and one turned off is no longer read (#247).
        if (i == 5) changed.ball_sources = 1;
        CHECK(burndot::settings_need_rescan(base, changed));
    }
}

// A weekly limit shows only while its live switch is on, whatever wrote it (#344).
TEST(weekly_limit_follows_its_switch) {
    using burndot::Source;
    burndot::Settings settings;
    CHECK(!burndot::weekly_limit_shown(settings, Source::Codex));
    CHECK(!burndot::weekly_limit_shown(settings, Source::Claude));
    CHECK(!burndot::weekly_limit_shown(settings, Source::Antigravity));
    settings.codex_quota = true;
    CHECK(burndot::weekly_limit_shown(settings, Source::Codex));
    CHECK(!burndot::weekly_limit_shown(settings, Source::Claude));
    settings.claude_quota = true;
    settings.antigravity_quota = true;
    CHECK(burndot::weekly_limit_shown(settings, Source::Claude));
    CHECK(burndot::weekly_limit_shown(settings, Source::Antigravity));
    // The switches do not start a scan; the window hides or shows the line at once.
    CHECK(!burndot::settings_need_rescan(burndot::Settings{}, settings));
}
}  // namespace
