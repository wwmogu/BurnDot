#include "test_runner.hpp"

#include "burndot/skin.hpp"

#include <cstddef>
#include <cstdint>

namespace {

using burndot::HighContrastColor;
using burndot::SkinRole;

SkinRole role_at(std::size_t i) { return static_cast<SkinRole>(i); }

// High contrast as it was decided before roles existed: by comparing the colour value.
HighContrastColor by_value(std::uint32_t rgb) {
    using H = HighContrastColor;
    if (rgb == 0x161D27 || rgb == 0x1B2430) return H::Window;
    if (rgb == 0xF4F1EA || rgb == 0x9AA4B2 || rgb == 0x2C3848) return H::WindowText;
    if (rgb == 0xE0A106 || rgb == 0x3DDC97) return H::Highlight;
    if (rgb == 0xE85D4C) return H::HotLight;
    return H::None;
}

}  // namespace

TEST(builtin_skin_keeps_the_current_colours_and_sizes) {
    constexpr auto skin = burndot::builtin_skin();
    const auto& p = skin.dark;
    CHECK_EQ(p[SkinRole::Surface], 0x161D27u);
    CHECK_EQ(p[SkinRole::SurfaceRaised], 0x1B2430u);
    CHECK_EQ(p[SkinRole::Border], 0x2C3848u);
    CHECK_EQ(p[SkinRole::Ink], 0xF4F1EAu);
    CHECK_EQ(p[SkinRole::InkMuted], 0x9AA4B2u);
    CHECK_EQ(p[SkinRole::Accent], 0xE0A106u);
    CHECK_EQ(p[SkinRole::Focus], 0xF4F1EAu);
    CHECK_EQ(p[SkinRole::ChartBar], 0xE0A106u);
    CHECK_EQ(p[SkinRole::Success], 0x3DDC97u);
    CHECK_EQ(p[SkinRole::Warning], 0xE0A106u);
    CHECK_EQ(p[SkinRole::Error], 0xE85D4Cu);
    CHECK_EQ(p[SkinRole::SourceClaude], 0xE08A5Au);
    CHECK_EQ(p[SkinRole::SourceCodex], 0x3DDC97u);
    CHECK_EQ(p[SkinRole::SourceGrok], 0x8B93F5u);
    CHECK_EQ(p[SkinRole::SourcePi], 0x5BC0EBu);
    CHECK_EQ(p[SkinRole::SourceDsh], 0xF2A2C0u);
    CHECK(skin.light.rgb == skin.dark.rgb);
    CHECK(skin.style == burndot::SkinStyle::Smooth);
    CHECK_EQ(skin.metrics.card_radius, 16.f);
    CHECK_EQ(skin.metrics.control_radius, 6.f);
    CHECK_EQ(skin.metrics.ball_rim_width, 2.5f);
}

TEST(skin_colours_are_opaque_rgb) {
    constexpr auto skin = burndot::builtin_skin();
    for (std::size_t i = 0; i < burndot::kSkinRoleCount; ++i) {
        CHECK(skin.dark.rgb[i] <= 0xFFFFFFu);
        CHECK(skin.light.rgb[i] <= 0xFFFFFFu);
    }
}

TEST(source_roles_follow_source_order) {
    CHECK(burndot::source_role(burndot::Source::Claude) == SkinRole::SourceClaude);
    CHECK(burndot::source_role(burndot::Source::Codex) == SkinRole::SourceCodex);
    CHECK(burndot::source_role(burndot::Source::Grok) == SkinRole::SourceGrok);
    CHECK(burndot::source_role(burndot::Source::Pi) == SkinRole::SourcePi);
    CHECK(burndot::source_role(burndot::Source::Dsh) == SkinRole::SourceDsh);
}

TEST(high_contrast_by_role_matches_the_old_mapping_by_value) {
    constexpr auto skin = burndot::builtin_skin();
    for (std::size_t i = 0; i < burndot::kSkinRoleCount; ++i) {
        const auto role = role_at(i);
        CHECK(burndot::high_contrast_color(role) == by_value(skin.dark[role]));
    }
}
