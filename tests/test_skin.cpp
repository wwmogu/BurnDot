#include "test_runner.hpp"

#include "burndot/skin.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace {

using burndot::HighContrastColor;
using burndot::SkinChoice;
using burndot::SkinRole;

SkinRole role_at(std::size_t i) { return static_cast<SkinRole>(i); }

// A colour in OKLab (Ottosson 2020), where the straight-line distance follows how different two colours look.
using Lab = std::array<double, 3>;

double linear(std::uint32_t channel) {
    const double c = static_cast<double>(channel & 0xFF) / 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

Lab oklab(std::array<double, 3> rgb) {
    const double l = std::cbrt(0.4122214708 * rgb[0] + 0.5363325363 * rgb[1] + 0.0514459929 * rgb[2]);
    const double m = std::cbrt(0.2119034982 * rgb[0] + 0.6806995451 * rgb[1] + 0.1073969566 * rgb[2]);
    const double s = std::cbrt(0.0883024619 * rgb[0] + 0.2817188376 * rgb[1] + 0.6299787005 * rgb[2]);
    return {0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
            1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s};
}

// How the colour looks with full protanopia or deuteranopia (Machado, Oliveira and Fernandes 2009, severity 1),
// or as it is.
enum class Vision { Normal, Protan, Deutan };

Lab seen(std::uint32_t rgb, Vision vision) {
    std::array<double, 3> c{linear(rgb >> 16), linear(rgb >> 8), linear(rgb)};
    using M = std::array<std::array<double, 3>, 3>;
    static constexpr M kProtan{{{0.152286, 1.052583, -0.204868},
                                {0.114503, 0.786281, 0.099216},
                                {-0.003882, -0.048116, 1.051998}}};
    static constexpr M kDeutan{{{0.367322, 0.860646, -0.227968},
                                {0.280085, 0.672501, 0.047413},
                                {-0.011820, 0.042940, 0.968881}}};
    if (vision != Vision::Normal) {
        const M& m = vision == Vision::Protan ? kProtan : kDeutan;
        std::array<double, 3> out{};
        for (std::size_t i = 0; i < 3; ++i)
            out[i] = std::clamp(m[i][0] * c[0] + m[i][1] * c[1] + m[i][2] * c[2], 0.0, 1.0);
        c = out;
    }
    return oklab(c);
}

double distance(std::uint32_t a, std::uint32_t b, Vision vision) {
    const Lab p = seen(a, vision), q = seen(b, vision);
    return std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]);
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
    CHECK_EQ(d[SkinRole::SourceCodex], 0x5AE6C6u);
    CHECK_EQ(d[SkinRole::SourceGrok], 0x8B85DEu);
    CHECK_EQ(d[SkinRole::SourcePi], 0x5DB2CCu);
    CHECK_EQ(d[SkinRole::SourceDsh], 0xC96FA4u);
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
    CHECK_EQ(l[SkinRole::SourceCodex], 0x00997Fu);
    CHECK_EQ(l[SkinRole::SourceGrok], 0x7C76CDu);
    CHECK_EQ(l[SkinRole::SourcePi], 0x046F87u);
    CHECK_EQ(l[SkinRole::SourceDsh], 0x812E63u);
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
    CHECK_EQ(d[SkinRole::SourceCodex], 0x5AE6C6u);
    CHECK_EQ(d[SkinRole::SourceGrok], 0x8B85DEu);
    CHECK_EQ(d[SkinRole::SourcePi], 0x5DB2CCu);
    CHECK_EQ(d[SkinRole::SourceDsh], 0xC96FA4u);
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
    CHECK_EQ(l[SkinRole::SourceCodex], 0x00997Fu);
    CHECK_EQ(l[SkinRole::SourceGrok], 0x7C76CDu);
    CHECK_EQ(l[SkinRole::SourcePi], 0x046F87u);
    CHECK_EQ(l[SkinRole::SourceDsh], 0x812E63u);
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

TEST(builtin_source_colours_stay_apart_in_every_palette) {
    // Every pair of sources can sit side by side in a stacked bar or the legend, so every pair must differ
    // clearly, also for red-green colour blindness (about 1 in 12 men), in each built-in palette. The
    // palette was picked for these distances (#285): with 27 sources hue alone runs out, so the colours
    // differ in lightness and chroma too. A new source needs a colour that keeps these limits.
    constexpr double kApart = 0.055;          // OKLab distance with full colour vision
    constexpr double kApartRedGreen = 0.03;   // and as seen with protanopia or deuteranopia
    for (const auto choice : burndot::kBuiltinSkins) {
        const auto skin = burndot::builtin_skin(choice);
        for (const auto* palette : {&skin.dark, &skin.light}) {
            const auto& p = *palette;
            for (int i = 0; i < burndot::kSourceCount; ++i) {
                const auto a = p[burndot::source_role(static_cast<burndot::Source>(i))];
                // Not to be taken for the amber of a missing price or a partial read.
                CHECK(distance(a, p[SkinRole::Warning], Vision::Normal) >= kApart);
                for (int j = i + 1; j < burndot::kSourceCount; ++j) {
                    const auto b = p[burndot::source_role(static_cast<burndot::Source>(j))];
                    CHECK(distance(a, b, Vision::Normal) >= kApart);
                    CHECK(distance(a, b, Vision::Protan) >= kApartRedGreen);
                    CHECK(distance(a, b, Vision::Deutan) >= kApartRedGreen);
                }
            }
        }
    }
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
    // In role order: surfaces, text and lines, highlighted marks, the error colour, then the twenty-seven sources,
    // then the ball's rim, an outline like Border.
    constexpr H expected[burndot::kSkinRoleCount] = {
        H::Window,     H::Window,    H::WindowText, H::WindowText, H::WindowText, H::Highlight,
        H::WindowText, H::Highlight, H::Highlight,  H::Highlight,  H::HotLight,   H::Highlight,
        H::Highlight,  H::Highlight, H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,
        H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::Highlight,  H::WindowText,
    };
    for (std::size_t i = 0; i < burndot::kSkinRoleCount; ++i) {
        CHECK(burndot::high_contrast_color(role_at(i)) == expected[i]);
        CHECK(burndot::high_contrast_color(role_at(i)) != H::None);
    }
}
