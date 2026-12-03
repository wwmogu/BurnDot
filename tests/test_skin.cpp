#include "test_runner.hpp"

#include "burndot/skin.hpp"

#include <cstddef>
#include <cstdint>

namespace {

using burndot::HighContrastColor;
using burndot::SkinRole;

SkinRole role_at(std::size_t i) { return static_cast<SkinRole>(i); }

// High contrast as it was decided before roles existed: by comparing the colour value. The values are
// the palette of that time, frozen here in role order, so the mapping stays the same as the palette changes.
constexpr std::uint32_t kPreRolePalette[burndot::kSkinRoleCount] = {
    0x161D27, 0x1B2430, 0x2C3848, 0xF4F1EA, 0x9AA4B2, 0xE0A106, 0xF4F1EA, 0xE0A106,
    0x3DDC97, 0xE0A106, 0xE85D4C, 0xE08A5A, 0x3DDC97, 0x8B93F5, 0x5BC0EB, 0xF2A2C0,
};

HighContrastColor by_value(std::uint32_t rgb) {
    using H = HighContrastColor;
    if (rgb == 0x161D27 || rgb == 0x1B2430) return H::Window;
    if (rgb == 0xF4F1EA || rgb == 0x9AA4B2 || rgb == 0x2C3848) return H::WindowText;
    if (rgb == 0xE0A106 || rgb == 0x3DDC97) return H::Highlight;
    if (rgb == 0xE85D4C) return H::HotLight;
    return H::None;
}

}  // namespace

TEST(builtin_skin_is_the_bite_palette_with_the_current_sizes) {
    constexpr auto skin = burndot::builtin_skin();
    const auto& d = skin.dark;
    CHECK_EQ(d[SkinRole::Surface], 0x191B1Du);
    CHECK_EQ(d[SkinRole::SurfaceRaised], 0x24272Au);
    CHECK_EQ(d[SkinRole::Border], 0x42464Au);
    CHECK_EQ(d[SkinRole::Ink], 0xF4F4F2u);
    CHECK_EQ(d[SkinRole::InkMuted], 0xA8A8A8u);
    CHECK_EQ(d[SkinRole::Accent], 0xF09662u);
    CHECK_EQ(d[SkinRole::Focus], 0xF4F4F2u);
    CHECK_EQ(d[SkinRole::ChartBar], 0x5A5E63u);
    CHECK_EQ(d[SkinRole::Success], 0x70C59Au);
    CHECK_EQ(d[SkinRole::Warning], 0xEDBD65u);
    CHECK_EQ(d[SkinRole::Error], 0xFF938Cu);
    CHECK_EQ(d[SkinRole::SourceClaude], 0xDB9875u);
    CHECK_EQ(d[SkinRole::SourceCodex], 0x65BBA4u);
    CHECK_EQ(d[SkinRole::SourceGrok], 0xA49CDDu);
    CHECK_EQ(d[SkinRole::SourcePi], 0x75B9D9u);
    CHECK_EQ(d[SkinRole::SourceDsh], 0xD397B5u);
    const auto& l = skin.light;
    CHECK_EQ(l[SkinRole::Surface], 0xF8F8F7u);
    CHECK_EQ(l[SkinRole::SurfaceRaised], 0xFFFFFFu);
    CHECK_EQ(l[SkinRole::Border], 0xD1D3D4u);
    CHECK_EQ(l[SkinRole::Ink], 0x202224u);
    CHECK_EQ(l[SkinRole::InkMuted], 0x545454u);
    CHECK_EQ(l[SkinRole::Accent], 0x974419u);
    CHECK_EQ(l[SkinRole::Focus], 0x202224u);
    CHECK_EQ(l[SkinRole::ChartBar], 0xBFC3C7u);
    CHECK_EQ(l[SkinRole::Success], 0x236644u);
    CHECK_EQ(l[SkinRole::Warning], 0x805500u);
    CHECK_EQ(l[SkinRole::Error], 0xA32F31u);
    CHECK_EQ(l[SkinRole::SourceClaude], 0xA45431u);
    CHECK_EQ(l[SkinRole::SourceCodex], 0x297864u);
    CHECK_EQ(l[SkinRole::SourceGrok], 0x6858A3u);
    CHECK_EQ(l[SkinRole::SourcePi], 0x35718Cu);
    CHECK_EQ(l[SkinRole::SourceDsh], 0x965476u);
    CHECK(skin.style == burndot::SkinStyle::Smooth);
    CHECK_EQ(skin.metrics.card_radius, 16.f);
    CHECK_EQ(skin.metrics.control_radius, 6.f);
    CHECK_EQ(skin.metrics.ball_rim_width, 1.f);
}

TEST(contrast_ratio_follows_wcag) {
    CHECK_NEAR(burndot::contrast_ratio(0x000000, 0xFFFFFF), 21.0, 1e-9);
    CHECK_NEAR(burndot::contrast_ratio(0xFFFFFF, 0x000000), 21.0, 1e-9);
    CHECK_NEAR(burndot::contrast_ratio(0x777777, 0x777777), 1.0, 1e-9);
    // #767676 on white is the usual example of a grey that just passes 4.5:1.
    CHECK_NEAR(burndot::contrast_ratio(0x767676, 0xFFFFFF), 4.54, 0.01);
}

TEST(builtin_text_meets_wcag_aa_in_both_themes) {
    constexpr auto skin = burndot::builtin_skin();
    for (const auto* palette : {&skin.dark, &skin.light}) {
        const auto& p = *palette;
        for (const auto background : {SkinRole::Surface, SkinRole::SurfaceRaised}) {
            CHECK(burndot::contrast_ratio(p[SkinRole::Ink], p[background]) >= 4.5);
            CHECK(burndot::contrast_ratio(p[SkinRole::InkMuted], p[background]) >= 4.5);
        }
        // A selected pill or segment is filled with the accent and labelled in the surface colour.
        CHECK(burndot::contrast_ratio(p[SkinRole::Surface], p[SkinRole::Accent]) >= 4.5);
        // The ball draws a failed scan's "!" in the error colour on the surface.
        CHECK(burndot::contrast_ratio(p[SkinRole::Error], p[SkinRole::Surface]) >= 4.5);
    }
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
    for (std::size_t i = 0; i < burndot::kSkinRoleCount; ++i) {
        const auto role = role_at(i);
        CHECK(burndot::high_contrast_color(role) == by_value(kPreRolePalette[i]));
    }
}
