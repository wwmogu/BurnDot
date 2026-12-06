#include "test_runner.hpp"

#include "burndot/skin.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace {

using burndot::HighContrastColor;
using burndot::SkinChoice;
using burndot::SkinRole;

SkinRole role_at(std::size_t i) { return static_cast<SkinRole>(i); }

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
    CHECK_EQ(d[SkinRole::BallRim], 0x42464Au);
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
    CHECK_EQ(l[SkinRole::BallRim], 0x8A8D90u);
    CHECK(skin.style == burndot::SkinStyle::Smooth);
    CHECK_EQ(skin.metrics.card_radius, 8.f);
    CHECK_EQ(skin.metrics.control_radius, 4.f);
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

TEST(light_ball_rim_stands_out_from_the_face_and_a_white_desktop) {
    constexpr auto skin = burndot::builtin_skin();
    // WCAG 2 asks 3:1 for the edge of a user interface component. The ball sits on the desktop, so its
    // rim must stand out from both its own face and a white wallpaper or window behind it.
    CHECK(burndot::contrast_ratio(skin.light[SkinRole::BallRim], skin.light[SkinRole::Surface]) >= 3.0);
    CHECK(burndot::contrast_ratio(skin.light[SkinRole::BallRim], 0xFFFFFF) >= 3.0);
    // The dark ball keeps the hairline it had, in the border colour.
    CHECK_EQ(skin.dark[SkinRole::BallRim], skin.dark[SkinRole::Border]);
}

TEST(skin_colours_are_opaque_rgb) {
    constexpr auto skin = burndot::builtin_skin();
    for (std::size_t i = 0; i < burndot::kSkinRoleCount; ++i) {
        CHECK(skin.dark.rgb[i] <= 0xFFFFFFu);
        CHECK(skin.light.rgb[i] <= 0xFFFFFFu);
    }
}

TEST(pixel_skin_has_its_palette_and_square_sizes) {
    constexpr auto skin = burndot::builtin_skin(SkinChoice::Pixel);
    const auto& d = skin.dark;
    CHECK_EQ(d[SkinRole::Surface], 0x1B1D22u);
    CHECK_EQ(d[SkinRole::SurfaceRaised], 0x262932u);
    CHECK_EQ(d[SkinRole::Border], 0x4A4F5Cu);
    CHECK_EQ(d[SkinRole::Ink], 0xF2EFE6u);
    CHECK_EQ(d[SkinRole::InkMuted], 0xA9A79Fu);
    CHECK_EQ(d[SkinRole::Accent], 0xFF9B54u);
    CHECK_EQ(d[SkinRole::Focus], d[SkinRole::Ink]);
    CHECK_EQ(d[SkinRole::ChartBar], 0x5B606Du);
    CHECK_EQ(d[SkinRole::Success], 0x70C59Au);
    CHECK_EQ(d[SkinRole::Warning], 0xEDBD65u);
    CHECK_EQ(d[SkinRole::Error], 0xFF938Cu);
    CHECK_EQ(d[SkinRole::SourceClaude], 0xDB9875u);
    CHECK_EQ(d[SkinRole::SourceCodex], 0x65BBA4u);
    CHECK_EQ(d[SkinRole::SourceGrok], 0xA49CDDu);
    CHECK_EQ(d[SkinRole::SourcePi], 0x75B9D9u);
    CHECK_EQ(d[SkinRole::SourceDsh], 0xD397B5u);
    CHECK_EQ(d[SkinRole::BallRim], 0x9AA0AEu);
    const auto& l = skin.light;
    CHECK_EQ(l[SkinRole::Surface], 0xF3EFE3u);
    CHECK_EQ(l[SkinRole::SurfaceRaised], 0xFFFDF6u);
    CHECK_EQ(l[SkinRole::Border], 0xC9C2AEu);
    CHECK_EQ(l[SkinRole::Ink], 0x23221Eu);
    CHECK_EQ(l[SkinRole::InkMuted], 0x5A574Eu);
    CHECK_EQ(l[SkinRole::Accent], 0x9A4212u);
    CHECK_EQ(l[SkinRole::Focus], l[SkinRole::Ink]);
    CHECK_EQ(l[SkinRole::ChartBar], 0xBDB6A2u);
    CHECK_EQ(l[SkinRole::Success], 0x236644u);
    CHECK_EQ(l[SkinRole::Warning], 0x805500u);
    CHECK_EQ(l[SkinRole::Error], 0xA32F31u);
    CHECK_EQ(l[SkinRole::SourceClaude], 0xA45431u);
    CHECK_EQ(l[SkinRole::SourceCodex], 0x297864u);
    CHECK_EQ(l[SkinRole::SourceGrok], 0x6858A3u);
    CHECK_EQ(l[SkinRole::SourcePi], 0x35718Cu);
    CHECK_EQ(l[SkinRole::SourceDsh], 0x965476u);
    CHECK_EQ(l[SkinRole::BallRim], 0x8C8778u);
    CHECK(skin.style == burndot::SkinStyle::Pixel);
    CHECK_EQ(skin.metrics.card_radius, 2.f);
    CHECK_EQ(skin.metrics.control_radius, 0.f);
    CHECK_EQ(skin.metrics.ball_rim_width, 2.f);
}

TEST(every_builtin_skin_meets_wcag_in_both_themes) {
    for (const auto choice : burndot::kBuiltinSkins) {
        const auto skin = burndot::builtin_skin(choice);
        for (const auto* palette : {&skin.dark, &skin.light}) {
            const auto& p = *palette;
            for (const auto background : {SkinRole::Surface, SkinRole::SurfaceRaised}) {
                CHECK(burndot::contrast_ratio(p[SkinRole::Ink], p[background]) >= 4.5);
                CHECK(burndot::contrast_ratio(p[SkinRole::InkMuted], p[background]) >= 4.5);
            }
            CHECK(burndot::contrast_ratio(p[SkinRole::Surface], p[SkinRole::Accent]) >= 4.5);
            CHECK(burndot::contrast_ratio(p[SkinRole::Error], p[SkinRole::Surface]) >= 4.5);
            for (std::size_t i = 0; i < burndot::kSkinRoleCount; ++i) CHECK(p.rgb[i] <= 0xFFFFFFu);
        }
        // The rim is the edge of a user interface component: 3:1 against the ball's own face. The light
        // ball usually sits on a white or light grey desktop.
        CHECK(burndot::contrast_ratio(skin.light[SkinRole::BallRim], skin.light[SkinRole::Surface]) >= 3.0);
        CHECK(burndot::contrast_ratio(skin.light[SkinRole::BallRim], 0xFFFFFF) >= 3.0);
    }
}

TEST(pixel_ball_rim_stands_out_from_the_face_in_both_themes) {
    // BITE's dark ball keeps its border-coloured hairline (see above); Pixel's heavier rim must reach 3:1
    // against the face in the dark theme too.
    constexpr auto skin = burndot::builtin_skin(SkinChoice::Pixel);
    CHECK(burndot::contrast_ratio(skin.dark[SkinRole::BallRim], skin.dark[SkinRole::Surface]) >= 3.0);
    CHECK(burndot::contrast_ratio(skin.light[SkinRole::BallRim], skin.light[SkinRole::Surface]) >= 3.0);
}

TEST(skin_ids_round_trip_and_unknown_ids_are_bite) {
    for (const auto choice : burndot::kBuiltinSkins) CHECK(burndot::skin_from_id(burndot::skin_id(choice)) == choice);
    CHECK_EQ(std::string(burndot::skin_id(SkinChoice::Bite)), "bite");
    CHECK_EQ(std::string(burndot::skin_id(SkinChoice::Pixel)), "pixel");
    CHECK(burndot::skin_from_id("") == SkinChoice::Bite);
    CHECK(burndot::skin_from_id("Pixel") == SkinChoice::Bite);
    CHECK(burndot::skin_from_id("retro") == SkinChoice::Bite);
    // builtin_skin() with no choice is still BITE.
    CHECK(burndot::builtin_skin(SkinChoice::Bite).dark.rgb == burndot::builtin_skin().dark.rgb);
    CHECK(burndot::builtin_skin(SkinChoice::Bite).light.rgb == burndot::builtin_skin().light.rgb);
    CHECK(burndot::builtin_skin(SkinChoice::Bite).style == burndot::SkinStyle::Smooth);
}

TEST(source_roles_follow_source_order) {
    CHECK(burndot::source_role(burndot::Source::Claude) == SkinRole::SourceClaude);
    CHECK(burndot::source_role(burndot::Source::Codex) == SkinRole::SourceCodex);
    CHECK(burndot::source_role(burndot::Source::Grok) == SkinRole::SourceGrok);
    CHECK(burndot::source_role(burndot::Source::Pi) == SkinRole::SourcePi);
    CHECK(burndot::source_role(burndot::Source::Dsh) == SkinRole::SourceDsh);
}

TEST(high_contrast_gives_every_role_a_system_colour) {
    using H = HighContrastColor;
    // In role order: surfaces, text and lines, highlighted marks, the error colour, then the twenty-six sources,
    // then the ball's rim, an outline like Border.
    constexpr H expected[burndot::kSkinRoleCount] = {
        H::Window,     H::Window,    H::WindowText, H::WindowText, H::WindowText, H::Highlight,
        H::WindowText, H::Highlight, H::Highlight,  H::Highlight,  H::HotLight,   H::Highlight,
        H::Highlight,  H::Highlight, H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,
        H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::WindowText,
    };
    for (std::size_t i = 0; i < burndot::kSkinRoleCount; ++i) {
        CHECK(burndot::high_contrast_color(role_at(i)) == expected[i]);
        CHECK(burndot::high_contrast_color(role_at(i)) != H::None);
    }
}
