#include "test_runner.hpp"

#include "burndot/skin.hpp"
#include "burndot/skin_file.hpp"

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>

namespace {

using burndot::SkinErrorCode;
using burndot::SkinRole;
using burndot::SkinStyle;
using Code = SkinErrorCode;

// The built-in Pixel skin as a skin.json file. #149 ships this text as the example skin.
constexpr std::string_view kPixelJson = R"json({
  "skinFormat": 1,
  "name": "Pixel",
  "style": "pixel",
  "dark": {
    "surface": "#1B1D22",
    "surfaceRaised": "#262932",
    "border": "#4A4F5C",
    "ink": "#F2EFE6",
    "inkMuted": "#A9A79F",
    "accent": "#FF9B54",
    "focus": "#F2EFE6",
    "chartBar": "#5B606D",
    "success": "#70C59A",
    "warning": "#EDBD65",
    "error": "#FF938C",
    "ballRim": "#9AA0AE",
    "source": {
      "claude": "#DB9875",
      "codex": "#5AE6C6",
      "grok": "#8B85DE",
      "pi": "#5DB2CC",
      "dsh": "#C96FA4",
      "antigravity": "#909B2F",
      "gemini": "#B6AAFF",
      "copilot": "#D0D267",
      "hermes": "#53A48A",
      "qwen": "#ACD9A2",
      "kimi": "#78D9FE",
      "amp": "#A781B8",
      "droid": "#C37C76",
      "codebuff": "#C88FBB",
      "cline": "#76CF8A",
      "goose": "#B5C159",
      "opencode": "#6BCAC9",
      "kilo": "#7CA2F6",
      "zcode": "#E89FB5",
      "openclaw": "#B8A636",
      "omp": "#7293CA",
      "devin": "#E680A1",
      "mux": "#57BC80",
      "zed": "#E19AE5",
      "forge": "#B88FE6",
      "vibe": "#FDADE2",
      "minimax": "#DE4E5A"
    }
  },
  "light": {
    "surface": "#F3EFE3",
    "surfaceRaised": "#FFFDF6",
    "border": "#C9C2AE",
    "ink": "#23221E",
    "inkMuted": "#5A574E",
    "accent": "#9A4212",
    "focus": "#23221E",
    "chartBar": "#BDB6A2",
    "success": "#236644",
    "warning": "#805500",
    "error": "#A32F31",
    "ballRim": "#8C8778",
    "source": {
      "claude": "#A45431",
      "codex": "#00997F",
      "grok": "#7C76CD",
      "pi": "#046F87",
      "dsh": "#812E63",
      "antigravity": "#818C19",
      "gemini": "#534294",
      "copilot": "#565602",
      "hermes": "#06614B",
      "qwen": "#66915C",
      "kimi": "#0391B7",
      "amp": "#654274",
      "droid": "#7D3D39",
      "codebuff": "#834F78",
      "cline": "#2D8949",
      "goose": "#626A09",
      "opencode": "#198585",
      "kilo": "#3E5FAD",
      "zcode": "#9F5D72",
      "openclaw": "#857505",
      "omp": "#345284",
      "devin": "#9C3E60",
      "mux": "#0B7643",
      "zed": "#9A579E",
      "forge": "#754D9E",
      "vibe": "#B5619B",
      "minimax": "#720024"
    }
  },
  "metrics": { "cardRadius": 2, "controlRadius": 0, "ballRimWidth": 2 },
  "mark": {
    "mask": [
      "..###...",
      ".####...",
      "#####..#",
      "########",
      "########",
      "########",
      ".######.",
      "..####.."
    ]
  }
}
)json";

bool same_skin(const burndot::Skin& a, const burndot::Skin& b) {
    return a.style == b.style && a.dark.rgb == b.dark.rgb && a.light.rgb == b.light.rgb &&
           a.metrics.card_radius == b.metrics.card_radius && a.metrics.control_radius == b.metrics.control_radius &&
           a.metrics.ball_rim_width == b.metrics.ball_rim_width && a.mark.size == b.mark.size &&
           a.mark.rows == b.mark.rows;
}

burndot::SkinParseResult parse(std::string_view text) { return burndot::parse_skin_json(text); }

// The error code of a text that must be rejected; fails the test if it parses.
Code rejected(std::string_view text) {
    const auto result = parse(text);
    CHECK(!result.ok());
    return result.error.code;
}

std::string field_of(std::string_view text) { return parse(text).error.field; }

// {"skinFormat":1, <body>}
std::string skin(std::string_view body) { return std::string(R"({"skinFormat":1,)") + std::string(body) + "}"; }

}  // namespace

TEST(skin_format_v1_defaults_equal_todays_bite) {
    // The frozen defaults are a copy of BITE as it was when skin format 1 was defined. If BITE changes
    // on purpose, update this test (the defaults stay as they are, so existing skin files keep their
    // meaning); do not change skin_format_v1_defaults() to make it pass.
    // #285 gave BITE new source colours (Claude kept its own), so they differ from the frozen ones on purpose.
    // A source added after #285 (MiniMax Code) starts with the same colour in both.
    const auto frozen = burndot::skin_format_v1_defaults();
    auto today = burndot::builtin_skin();
    int changed = 0;
    for (int i = 0; i < burndot::kSourceCount; ++i) {
        const auto role = burndot::source_role(static_cast<burndot::Source>(i));
        changed += today.dark[role] != frozen.dark[role] ? 1 : 0;
        today.dark.set(role, frozen.dark[role]);
        today.light.set(role, frozen.light[role]);
    }
    CHECK_EQ(changed, burndot::kSourceCount - 2);
    CHECK_EQ(burndot::builtin_skin().dark[SkinRole::SourceClaude], frozen.dark[SkinRole::SourceClaude]);
    CHECK_EQ(burndot::builtin_skin().dark[SkinRole::SourceMiniMax], frozen.dark[SkinRole::SourceMiniMax]);
    CHECK(same_skin(frozen, today));
    CHECK(burndot::skin_format_v1_defaults().mark.empty());
}

TEST(skin_minimal_file_is_frozen_bite) {
    const auto result = parse(R"({"skinFormat":1})");
    CHECK(result.ok());
    CHECK(same_skin(result.skin->skin, burndot::skin_format_v1_defaults()));
    CHECK(result.skin->name.empty());
    // Whitespace around the document is fine.
    CHECK(parse(" \r\n\t{ \"skinFormat\" : 1 }\n\n").ok());
}

TEST(skin_pixel_json_parses_to_the_builtin_pixel_skin) {
    const auto result = parse(kPixelJson);
    CHECK(result.ok());
    CHECK(same_skin(result.skin->skin, burndot::pixel_skin()));
    CHECK_EQ(result.skin->name, std::string("Pixel"));
}

TEST(skin_header_example_parses) {
    // The sample as first drafted, with no light ballRim: BITE's light rim (#8A8D90) is only 2.98:1 on
    // this lighter surface, so the whole skin is rejected and the error names the pair.
    const auto draft = parse(R"({"skinFormat":1,"light":{"surface":"#F5F2E8","accent":"#944019"}})");
    CHECK(!draft.ok());
    CHECK(draft.error.code == Code::LowContrast);
    CHECK_EQ(draft.error.field, std::string("light.ballRim"));
    CHECK_EQ(draft.error.other_field, std::string("light.surface"));

    const auto result = parse(R"({
      "skinFormat": 1,
      "name": "Coal",
      "style": "pixel",
      "dark":  { "surface": "#202522", "accent": "#FFA667", "source": { "claude": "#DB9875" } },
      "light": { "surface": "#F5F2E8", "accent": "#944019", "ballRim": "#8C8778" },
      "metrics": { "cardRadius": 2, "controlRadius": 0, "ballRimWidth": 2 },
      "mark": { "mask": ["..###...", ".####...", "#####..#", "########",
                         "########", "########", ".######.", "..####.."] }
    })");
    CHECK(result.ok());
    if (!result.ok()) return;
    const auto& s = result.skin->skin;
    CHECK_EQ(result.skin->name, std::string("Coal"));
    CHECK(s.style == SkinStyle::Pixel);
    CHECK_EQ(s.dark[SkinRole::Surface], 0x202522u);
    CHECK_EQ(s.dark[SkinRole::Accent], 0xFFA667u);
    CHECK_EQ(s.dark[SkinRole::SourceClaude], 0xDB9875u);
    CHECK_EQ(s.light[SkinRole::Accent], 0x944019u);
    CHECK_EQ(s.mark.size, 8);
    CHECK(s.mark.rows == burndot::pixel_skin().mark.rows);
}

TEST(skin_builtin_skins_pass_every_contrast_rule) {
    for (const auto choice : burndot::kBuiltinSkins) {
        const auto skin = burndot::builtin_skin(choice);
        for (const auto& rule : burndot::skin_contrast_rules()) {
            for (const bool dark : {true, false}) {
                if (dark ? !rule.dark : !rule.light) continue;
                const auto& p = dark ? skin.dark : skin.light;
                const auto background = rule.background ? p[*rule.background] : rule.fixed_rgb;
                CHECK(burndot::contrast_ratio(p[rule.foreground], background) >= rule.ratio);
            }
        }
    }
    // The rules named in the issue that both built-ins meet.
    std::size_t text_rules = 0;
    for (const auto& rule : burndot::skin_contrast_rules()) text_rules += rule.ratio >= 4.5 ? 1 : 0;
    CHECK_EQ(text_rules, std::size_t{11});
}

TEST(skin_partial_palettes_and_unknown_keys) {
    const auto result = parse(skin(R"("dark":{"accent":"#ffa667","source":{"grok":"#B0A8E8"}},
        "light":{"error":"#A02020"},"future":{"x":[1,2,{"y":null}]},"metrics":{"cardRadius":0,"later":7},
        "mark":{"later":true})"));
    CHECK(result.ok());
    if (!result.ok()) return;
    auto expected = burndot::skin_format_v1_defaults();
    expected.dark.set(SkinRole::Accent, 0xFFA667);
    expected.dark.set(SkinRole::SourceGrok, 0xB0A8E8);
    expected.light.set(SkinRole::Error, 0xA02020);
    expected.metrics.card_radius = 0;
    CHECK(same_skin(result.skin->skin, expected));
}

TEST(skin_pixel_style_without_mark_keeps_the_bite_mark) {
    const auto result = parse(skin(R"("style":"pixel")"));
    CHECK(result.ok());
    CHECK(result.skin->skin.style == SkinStyle::Pixel);
    CHECK(result.skin->skin.mark.empty());
    CHECK(parse(skin(R"("style":"smooth")")).skin->skin.style == SkinStyle::Smooth);
}

TEST(skin_size_limit) {
    std::string body = R"({"skinFormat":1})";
    std::string exact = body + std::string(burndot::kSkinFileMaxBytes - body.size(), ' ');
    CHECK_EQ(exact.size(), burndot::kSkinFileMaxBytes);
    CHECK(parse(exact).ok());
    CHECK(rejected(exact + " ") == Code::TooLarge);
    CHECK(rejected(std::string(1 << 20, '{')) == Code::TooLarge);
}

TEST(skin_byte_order_mark_is_skipped_once) {
    const std::string bom = "\xEF\xBB\xBF";
    CHECK(parse(bom + R"({"skinFormat":1})").ok());
    CHECK(rejected(bom + bom + R"({"skinFormat":1})") == Code::Syntax);
    // The size limit counts the mark.
    std::string body = bom + R"({"skinFormat":1})";
    CHECK(rejected(body + std::string(burndot::kSkinFileMaxBytes + 1 - body.size(), ' ')) == Code::TooLarge);
}

TEST(skin_error_offsets_count_from_the_start_of_the_file) {
    // An error's offset counts from the first byte of the file, so a byte order mark before the text
    // moves it by 3 and it still points at the same character.
    const std::string bom = "\xEF\xBB\xBF";
    struct Case {
        std::string text;
        Code code;
        std::size_t offset;
    };
    const Case cases[] = {
        {"", Code::Syntax, 0},                                       // nothing after the mark
        {"   ", Code::Syntax, 0},                                    // only spaces
        {R"({"skinFormat":1,})", Code::Syntax, 15},                  // the trailing comma
        {R"({"skinFormat":1} x)", Code::TrailingContent, 17},        // the x
        {R"({"skinFormat":1 /* one */})", Code::Comment, 16},        // the slash
        {R"({"skinFormat":1,"x":NaN})", Code::NonFiniteNumber, 20},  // the N
    };
    for (const auto& c : cases) {
        const auto plain = parse(c.text);
        CHECK(plain.error.code == c.code);
        CHECK_EQ(plain.error.offset, c.offset);
        const auto marked = parse(bom + c.text);
        CHECK(marked.error.code == c.code);
        CHECK_EQ(marked.error.offset, c.offset + 3);
    }
}

TEST(skin_invalid_utf8_is_rejected) {
    const auto in_name = [](std::string bytes) { return skin(std::string(R"("name":")") + bytes + "\""); };
    CHECK(rejected(in_name("\xFF")) == Code::InvalidUtf8);
    CHECK(rejected(in_name("\xC0\xAF")) == Code::InvalidUtf8);          // overlong '/'
    CHECK(rejected(in_name("\xE0\x80\xAF")) == Code::InvalidUtf8);      // overlong '/'
    CHECK(rejected(in_name("\xED\xA0\x80")) == Code::InvalidUtf8);      // encoded U+D800
    CHECK(rejected(in_name("\xF4\x90\x80\x80")) == Code::InvalidUtf8);  // above U+10FFFF
    CHECK(rejected(in_name("\xE4\xB8")) == Code::InvalidUtf8);          // truncated
    CHECK(rejected(std::string(R"({"skinFormat":1})") + "\x80") == Code::InvalidUtf8);
    // In an unknown key.
    CHECK(rejected(skin("\"\xC3\x28\":1")) == Code::InvalidUtf8);
    // Lone surrogates written as escapes, in a value and in a key.
    CHECK(rejected(in_name("\\uD800")) == Code::InvalidUtf8);
    CHECK(rejected(in_name("\\uDC00")) == Code::InvalidUtf8);
    CHECK(rejected(in_name("\\uD800\\u0041")) == Code::InvalidUtf8);
    CHECK(rejected(skin("\"\\uD800x\":1")) == Code::InvalidUtf8);
    // A valid pair and real multi-byte text are fine.
    CHECK(parse(in_name("\\uD83D\\uDE00")).ok());
    CHECK(parse(in_name("\xE7\x85\xA4")).ok());
}

TEST(skin_json_syntax_errors) {
    CHECK(rejected("") == Code::Syntax);
    CHECK(rejected("   ") == Code::Syntax);
    CHECK(rejected("{") == Code::Syntax);
    CHECK(rejected(R"({"skinFormat":1,})") == Code::Syntax);
    CHECK(rejected(R"({'skinFormat':1})") == Code::Syntax);
    CHECK(rejected(R"({skinFormat:1})") == Code::Syntax);
    CHECK(rejected(R"({"skinFormat":01})") == Code::Syntax);
    CHECK(rejected("{\"skinFormat\":1,\"x\":\"a\\qb\"}") == Code::Syntax);
    CHECK(rejected("{\"skinFormat\":1,\"x\":\"a\tb\"}") == Code::Syntax);  // raw control character
    const auto result = parse(R"({"skinFormat":1,})");
    CHECK(result.error.offset > 0);
}

TEST(skin_trailing_content_and_comments) {
    CHECK(rejected(R"({"skinFormat":1} x)") == Code::TrailingContent);
    CHECK(rejected(R"({"skinFormat":1}{})") == Code::TrailingContent);
    CHECK(rejected(R"({"skinFormat":1},)") == Code::TrailingContent);
    CHECK(rejected(std::string(R"({"skinFormat":1})") + std::string(1, '\0')) == Code::TrailingContent);
    CHECK(rejected("// skin\n{\"skinFormat\":1}") == Code::Comment);
    CHECK(rejected(R"({"skinFormat":1 /* one */})") == Code::Comment);
    CHECK(rejected(R"({"skinFormat":1} // end)") == Code::Comment);
    CHECK(rejected(R"({"skinFormat":1} /* end */)") == Code::Comment);
}

TEST(skin_non_finite_numbers) {
    CHECK(rejected(skin(R"("x":NaN)")) == Code::NonFiniteNumber);
    CHECK(rejected(skin(R"("x":nan)")) == Code::NonFiniteNumber);
    CHECK(rejected(skin(R"("x":Infinity)")) == Code::NonFiniteNumber);
    CHECK(rejected(skin(R"("x":-Infinity)")) == Code::NonFiniteNumber);
    CHECK(rejected(skin(R"("x":1e999)")) == Code::NonFiniteNumber);
    CHECK(rejected(skin(R"("x":-1e999)")) == Code::NonFiniteNumber);
    CHECK(rejected(skin(R"("metrics":{"cardRadius":1e999})")) == Code::NonFiniteNumber);
    // A huge integer is read as a real: fine where unused, the wrong type for a metric.
    CHECK(parse(skin(R"("x":99999999999999999999)")).ok());
    CHECK(rejected(skin(R"("metrics":{"cardRadius":99999999999999999999})")) == Code::WrongType);
}

TEST(skin_root_must_be_an_object) {
    CHECK(rejected("[]") == Code::NotAnObject);
    CHECK(rejected("1") == Code::NotAnObject);
    CHECK(rejected(R"("skin")") == Code::NotAnObject);
    CHECK(rejected("null") == Code::NotAnObject);
    CHECK(rejected(R"([{"skinFormat":1}])") == Code::NotAnObject);
    CHECK(rejected("{}") == Code::MissingFormat);
}

TEST(skin_nesting_depth) {
    // The root is depth 1; "x" opens depth 2, so seven objects under the root reach depth 8.
    std::string deep = R"({"skinFormat":1,"x":)";
    for (int i = 0; i < 6; ++i) deep += R"({"a":)";
    deep += "{}";
    for (int i = 0; i < 6; ++i) deep += "}";
    deep += "}";
    CHECK(parse(deep).ok());
    std::string deeper = R"({"skinFormat":1,"x":)";
    for (int i = 0; i < 7; ++i) deeper += R"({"a":)";
    deeper += "{}";
    for (int i = 0; i < 7; ++i) deeper += "}";
    deeper += "}";
    CHECK(rejected(deeper) == Code::TooDeep);
    CHECK_EQ(field_of(deeper), std::string("x.a.a.a.a.a.a.a"));
    // Seven arrays under the root reach depth 8; an eighth is too deep.
    CHECK(parse(skin(R"("x":)" + std::string(7, '[') + "1" + std::string(7, ']'))).ok());
    CHECK(rejected(skin(R"("x":)" + std::string(8, '[') + "1" + std::string(8, ']'))) == Code::TooDeep);
    // A nesting bomb just inside the size limit.
    std::string bomb = R"({"skinFormat":1,"x":)";
    const std::size_t levels = (burndot::kSkinFileMaxBytes - bomb.size() - 1) / 2;
    bomb += std::string(levels, '[') + std::string(levels, ']') + "}";
    CHECK(bomb.size() <= burndot::kSkinFileMaxBytes);
    CHECK(rejected(bomb) == Code::TooDeep);
    std::string object_bomb = R"({"skinFormat":1,"x":)";
    std::string closing;
    while (object_bomb.size() + closing.size() + 8 < burndot::kSkinFileMaxBytes) {
        object_bomb += R"({"a":)";
        closing += "}";
    }
    object_bomb += "1" + closing + "}";
    CHECK(rejected(object_bomb) == Code::TooDeep);
    // Unbalanced: a syntax error, not a crash.
    CHECK(rejected(std::string(30000, '[')) == Code::Syntax);
}

TEST(skin_duplicate_keys_at_every_level) {
    CHECK(rejected(R"({"skinFormat":1,"skinFormat":1})") == Code::DuplicateKey);
    CHECK_EQ(field_of(R"({"skinFormat":1,"skinFormat":1})"), std::string("skinFormat"));
    CHECK(rejected(skin(R"("dark":{"ink":"#FFFFFF","ink":"#FFFFFF"})")) == Code::DuplicateKey);
    CHECK_EQ(field_of(skin(R"("dark":{"ink":"#FFFFFF","ink":"#FFFFFF"})")), std::string("dark.ink"));
    CHECK_EQ(field_of(skin(R"("light":{"source":{"pi":"#35718C","pi":"#35718C"}})")), std::string("light.source.pi"));
    CHECK_EQ(field_of(skin(R"("metrics":{"cardRadius":1,"cardRadius":2})")), std::string("metrics.cardRadius"));
    CHECK_EQ(field_of(skin(R"("mark":{"mask":null,"mask":null})")), std::string("mark.mask"));
    CHECK_EQ(field_of(skin(R"("x":[{"y":{"z":1,"z":2}}])")), std::string("x[0].y.z"));
    CHECK_EQ(field_of(skin(R"("dark":{},"dark":{})")), std::string("dark"));
    // Keys are compared after their escapes are decoded.
    CHECK(rejected(skin("\"dark\":{\"ink\":\"#FFFFFF\",\"\\u0069nk\":\"#FFFFFF\"}")) == Code::DuplicateKey);
    // Same key in different objects is fine.
    CHECK(parse(skin(R"("dark":{"ink":"#FFFFFF"},"light":{"ink":"#000000"})")).ok());
}

TEST(skin_format_must_be_the_integer_one) {
    CHECK(rejected(R"({"name":"x"})") == Code::MissingFormat);
    for (const char* value :
         {"2", "0", "-1", "\"1\"", "1.0", "1e0", "true", "null", "[1]", "{}", "18446744073709551617"}) {
        const auto text = std::string(R"({"skinFormat":)") + value + "}";
        CHECK(rejected(text) == Code::UnknownFormat);
        CHECK_EQ(field_of(text), std::string("skinFormat"));
    }
}

TEST(skin_style_values) {
    CHECK(rejected(skin(R"("style":"Pixel")")) == Code::UnknownStyle);
    CHECK(rejected(skin(R"("style":"retro")")) == Code::UnknownStyle);
    CHECK(rejected(skin(R"("style":"")")) == Code::UnknownStyle);
    CHECK(rejected(skin(R"("style":1)")) == Code::WrongType);
    CHECK(rejected(skin(R"("style":null)")) == Code::WrongType);
}

TEST(skin_colours_are_exact_rrggbb) {
    for (const char* bad :
         {"#FFF", "#FFFFFFFF", "FFFFFF", "#GGGGGG", "red", " #FFFFFF", "#FFFFFF ", "#FF FFF", "", "#", "0xFFFFFF",
          "#\xEF\xBC\xA6"  // fullwidth F
          "FFFFF"}) {
        const auto text = skin(std::string(R"("dark":{"ink":")") + bad + "\"}");
        CHECK(rejected(text) == Code::BadColor);
        CHECK_EQ(field_of(text), std::string("dark.ink"));
    }
    const auto lower = parse(skin(R"("dark":{"ink":"#fafbfc"})"));
    CHECK(lower.ok());
    CHECK_EQ(lower.skin->skin.dark[SkinRole::Ink], 0xFAFBFCu);
    CHECK(rejected(skin(R"("dark":{"ink":16777215})")) == Code::WrongType);
    CHECK(rejected(skin(R"("dark":{"ink":null})")) == Code::WrongType);
    CHECK_EQ(field_of(skin(R"("light":{"source":{"dsh":"#12345"}})")), std::string("light.source.dsh"));
}

TEST(skin_wrong_types_name_the_field) {
    CHECK_EQ(field_of(skin(R"("dark":[])")), std::string("dark"));
    CHECK_EQ(field_of(skin(R"("light":"#FFFFFF")")), std::string("light"));
    CHECK_EQ(field_of(skin(R"("dark":{"source":"#FFFFFF"})")), std::string("dark.source"));
    CHECK_EQ(field_of(skin(R"("metrics":[])")), std::string("metrics"));
    CHECK_EQ(field_of(skin(R"("mark":[])")), std::string("mark"));
    CHECK_EQ(field_of(skin(R"("mark":{"mask":"..##"})")), std::string("mark.mask"));
    CHECK_EQ(field_of(skin(R"("name":5)")), std::string("name"));
    for (const char* text : {R"("dark":[])", R"("dark":{"source":1})", R"("metrics":null)", R"("mark":true)",
                             R"("mark":{"mask":{}})", R"("name":null)"})
        CHECK(rejected(skin(text)) == Code::WrongType);
    std::string rows =
        R"("mark":{"mask":["########",1,"########","########","########","########","########","########"]})";
    CHECK(rejected(skin(rows)) == Code::WrongType);
    CHECK_EQ(field_of(skin(rows)), std::string("mark.mask[1]"));
}

TEST(skin_metrics_are_whole_and_in_range) {
    const auto metric = [](const char* key, const char* value) {
        return skin(std::string(R"("metrics":{")") + key + "\":" + value + "}");
    };
    const auto ok = parse(skin(R"("metrics":{"cardRadius":16,"controlRadius":8,"ballRimWidth":3})"));
    CHECK(ok.ok());
    CHECK_EQ(ok.skin->skin.metrics.card_radius, 16.f);
    CHECK_EQ(ok.skin->skin.metrics.control_radius, 8.f);
    CHECK_EQ(ok.skin->skin.metrics.ball_rim_width, 3.f);
    CHECK(parse(skin(R"("metrics":{"cardRadius":0,"controlRadius":0,"ballRimWidth":1})")).ok());
    struct Case {
        const char* key;
        const char* value;
        std::int64_t min, max;
    };
    for (const Case& c :
         {Case{"cardRadius", "17", 0, 16}, Case{"cardRadius", "-1", 0, 16}, Case{"controlRadius", "9", 0, 8},
          Case{"ballRimWidth", "0", 1, 3}, Case{"ballRimWidth", "4", 1, 3},
          Case{"cardRadius", "18446744073709551615", 0, 16}, Case{"cardRadius", "-9223372036854775808", 0, 16},
          Case{"ballRimWidth", "9223372036854775808", 1, 3}}) {
        const auto result = parse(metric(c.key, c.value));
        CHECK(!result.ok());
        CHECK(result.error.code == Code::OutOfRange);
        CHECK_EQ(result.error.field, std::string("metrics.") + c.key);
        CHECK_EQ(result.error.min, c.min);
        CHECK_EQ(result.error.max, c.max);
    }
    for (const char* value : {"2.5", "2.0", "-0.5", "\"2\"", "true", "null", "[2]", "2e0"})
        CHECK(rejected(metric("cardRadius", value)) == Code::WrongType);
}

TEST(skin_mark_masks) {
    const auto mask = [](std::string rows) { return skin(R"("mark":{"mask":[)" + rows + "]}"); };
    std::string sixteen;
    for (int y = 0; y < 16; ++y) {
        if (y) sixteen += ",";
        std::string row(16, '.');
        row[static_cast<std::size_t>(y)] = '#';
        sixteen += "\"" + row + "\"";
    }
    const auto big = parse(mask(sixteen));
    CHECK(big.ok());
    CHECK_EQ(big.skin->skin.mark.size, 16);
    CHECK(big.skin->skin.mark.on(0, 0));
    CHECK(big.skin->skin.mark.on(15, 15));
    CHECK(!big.skin->skin.mark.on(1, 0));

    const std::string full = R"("########")";
    const auto rows = [&](int n, const std::string& row) {
        std::string out;
        for (int i = 0; i < n; ++i) out += (i ? "," : "") + row;
        return out;
    };
    CHECK(rejected(mask(rows(7, full))) == Code::BadMaskSize);
    CHECK(rejected(mask(rows(9, full))) == Code::BadMaskSize);
    CHECK(rejected(mask("")) == Code::BadMaskSize);
    CHECK(rejected(mask(rows(16, full))) == Code::BadMaskSize);  // 16 rows of 8
    CHECK_EQ(field_of(mask(rows(7, full))), std::string("mark.mask"));
    const auto short_row = mask(rows(7, full) + R"(,"#######")");
    CHECK(rejected(short_row) == Code::BadMaskSize);
    CHECK_EQ(field_of(short_row), std::string("mark.mask[7]"));
    CHECK(rejected(mask(R"("#######x",)" + rows(7, full))) == Code::BadMaskCell);
    CHECK(rejected(mask(R"("#### ###",)" + rows(7, full))) == Code::BadMaskCell);
    CHECK(rejected(mask(R"("########",)" + rows(6, full) + R"(,"0000000O")")) == Code::BadMaskCell);
    const auto line_break = mask(rows(3, full) + ",\"########\\r\"," + rows(4, full));
    CHECK(rejected(line_break) == Code::MaskLineBreak);
    CHECK_EQ(field_of(line_break), std::string("mark.mask[3]"));
    CHECK(rejected(mask("\"####\\n###\"," + rows(7, full))) == Code::MaskLineBreak);
    CHECK(rejected(mask(rows(8, R"("........")"))) == Code::EmptyMask);
    CHECK_EQ(field_of(mask(rows(8, R"("........")"))), std::string("mark.mask"));
    // A mark with no mask is the BITE mark.
    CHECK(parse(skin(R"("mark":{})")).skin->skin.mark.empty());
}

TEST(skin_names) {
    const auto named = [](std::string value) { return skin(R"("name":")" + value + "\""); };
    CHECK_EQ(parse(named("  Coal  ")).skin->name, std::string("Coal"));
    CHECK_EQ(parse(named("\\u3000Coal\\u00A0")).skin->name, std::string("Coal"));
    CHECK_EQ(parse(named("   ")).skin->name, std::string());
    CHECK_EQ(parse(named("")).skin->name, std::string());
    CHECK_EQ(parse(named("Coal and Ash")).skin->name, std::string("Coal and Ash"));
    std::string forty_cjk;
    for (int i = 0; i < 40; ++i) forty_cjk += "\xE7\x85\xA4";  // U+7164
    CHECK(parse(named("  " + forty_cjk + "  ")).ok());
    CHECK(rejected(named(forty_cjk + "\xE7\x85\xA4")) == Code::BadName);
    CHECK(parse(named(std::string(40, 'a'))).ok());
    CHECK(rejected(named(std::string(41, 'a'))) == Code::BadName);
    for (const char* bad : {"a\\u0001b", "a\\tb", "a\\nb", "a\\u007Fb", "a\\u0085b", "a\\u202Eb", "a\\u2066b",
                            "a\\u2028b", "a\\u0000b"}) {
        CHECK(rejected(named(bad)) == Code::BadName);
        CHECK_EQ(field_of(named(bad)), std::string("name"));
    }
}

TEST(skin_contrast_failures_name_the_pair) {
    auto result = parse(skin(R"("dark":{"inkMuted":"#303336"})"));
    CHECK(!result.ok());
    CHECK(result.error.code == Code::LowContrast);
    CHECK_EQ(result.error.field, std::string("dark.inkMuted"));
    CHECK_EQ(result.error.other_field, std::string("dark.surface"));
    CHECK_EQ(result.error.required, 4.5);
    CHECK(result.error.measured < 4.5);
    CHECK(result.error.measured >= 1.0);

    // A surface change can break a default colour: the error still names the pair.
    result = parse(skin(R"("light":{"surfaceRaised":"#545454"})"));
    CHECK(!result.ok());
    CHECK_EQ(result.error.field, std::string("light.ink"));
    CHECK_EQ(result.error.other_field, std::string("light.surfaceRaised"));

    result = parse(skin(R"("light":{"accent":"#F09662"})"));
    CHECK_EQ(result.error.field, std::string("light.surface"));
    CHECK_EQ(result.error.other_field, std::string("light.accent"));

    result = parse(skin(R"("dark":{"source":{"pi":"#303030"}})"));
    CHECK_EQ(result.error.field, std::string("dark.source.pi"));
    CHECK_EQ(result.error.required, 3.0);

    result = parse(skin(R"("dark":{"focus":"#2A2D30"})"));
    CHECK_EQ(result.error.field, std::string("dark.focus"));

    result = parse(skin(R"("light":{"ballRim":"#D1D3D4"})"));
    CHECK_EQ(result.error.field, std::string("light.ballRim"));
    CHECK_EQ(result.error.other_field, std::string("light.surface"));

    // A light rim that only fails against a white desktop.
    result = parse(skin(R"("light":{"surface":"#303030","surfaceRaised":"#3A3A3A","ink":"#FFFFFF",
        "inkMuted":"#D0D0D0","accent":"#FFB080","focus":"#FFFFFF","success":"#80E0A0","warning":"#F0C070",
        "error":"#FF9090","ballRim":"#B0B0B0",
        "source":{"claude":"#E0A080","codex":"#70C0A0","grok":"#B0A0E0","pi":"#80C0E0","dsh":"#E0A0C0",
        "antigravity":"#B8D080"}})"));
    CHECK(!result.ok());
    CHECK_EQ(result.error.field, std::string("light.ballRim"));
    CHECK_EQ(result.error.other_field, std::string("#FFFFFF"));

    result = parse(skin(R"("dark":{"error":"#802020"})"));
    CHECK_EQ(result.error.field, std::string("dark.error"));
    result = parse(skin(R"("light":{"warning":"#E0C060"})"));
    CHECK_EQ(result.error.field, std::string("light.warning"));

    // Not checked: border, chartBar and the dark ball rim (see skin_contrast_rules()).
    CHECK(parse(skin(R"("dark":{"border":"#191B1D","chartBar":"#191B1D","ballRim":"#191B1D"},
        "light":{"border":"#F8F8F7","chartBar":"#F8F8F7"})"))
              .ok());
}

TEST(skin_source_added_after_format_one_never_rejects_an_old_skin) {
    // A 0.6 skin: its own light-grey dark surface with dark ink and dark source colours, and no
    // source.gemini, which did not exist yet. Gemini's default would fail 3:1 on that surface.
    const std::string old_skin = skin(R"("dark":{"surface":"#C0C0C0","surfaceRaised":"#D0D0D0","ink":"#000000",
        "inkMuted":"#202020","accent":"#303030","focus":"#000000","success":"#004000","warning":"#403000",
        "error":"#600000","source":{"claude":"#402010","codex":"#004030","grok":"#302060","pi":"#103050",
        "dsh":"#502040","antigravity":"#304010"}})");
    auto result = parse(old_skin);
    CHECK(result.ok());
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceGemini], 0x202020u);   // the file's muted ink
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceGemini], 0x3D5BB5u);  // the default passes there
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceCopilot], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceCopilot], 0x8B3DAEu);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceHermes], 0x202020u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceQwen], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceQwen], 0x2F7A3Au);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceKimi], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceKimi], 0xA82A45u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceAmp], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceAmp], 0x962E96u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceDroid], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceDroid], 0x6B6413u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceCodebuff], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceCodebuff], 0x16707Cu);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceCline], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceCline], 0x1B7046u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceGoose], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceGoose], 0x5A6B00u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceOpenCode], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceOpenCode], 0x4A5A6Au);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceKilo], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceKilo], 0x8A4A10u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceZCode], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceZCode], 0x2A4BB0u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceOpenClaw], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceOpenClaw], 0xB03A20u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceOmp], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceOmp], 0x3216A0u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceDevin], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceDevin], 0xB9730Fu);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceMux], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceMux], 0x7E0707u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceZed], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceZed], 0x2B2B2Bu);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceForge], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceForge], 0x269B08u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceMistralVibe], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceMistralVibe], 0x7E0746u);
    CHECK_EQ(result.skin->skin.dark[SkinRole::SourceMiniMax], 0x202020u);
    CHECK_EQ(result.skin->skin.light[SkinRole::SourceMiniMax], 0x720024u);

    // A Gemini colour the file sets is checked as usual.
    result = parse(skin(R"("dark":{"source":{"gemini":"#303030"}})"));
    CHECK(!result.ok());
    CHECK_EQ(result.error.field, std::string("dark.source.gemini"));

    // The six format-1 source colours keep their frozen defaults and their check.
    result = parse(skin(R"("dark":{"surface":"#C0C0C0","surfaceRaised":"#D0D0D0","ink":"#000000",
        "inkMuted":"#202020","accent":"#303030","focus":"#000000","success":"#004000","warning":"#403000",
        "error":"#600000"})"));
    CHECK(!result.ok());
    CHECK_EQ(result.error.field, std::string("dark.source.claude"));
}

TEST(skin_error_ids_are_distinct) {
    std::set<std::string> ids;
    for (int i = 0; i <= static_cast<int>(Code::LowContrast); ++i)
        ids.insert(burndot::skin_error_code_id(static_cast<Code>(i)));
    CHECK_EQ(ids.size(), static_cast<std::size_t>(Code::LowContrast) + 1);
    CHECK(ids.count("unknown") == 0);
    CHECK_EQ(std::string(burndot::skin_role_key(SkinRole::InkMuted)), std::string("inkMuted"));
    CHECK_EQ(std::string(burndot::skin_role_key(SkinRole::SourceDsh)), std::string("source.dsh"));
}

TEST(skin_parser_survives_every_prefix_and_byte_flip) {
    // Cut the example at every length and flip every byte to a few hostile values: each text either
    // parses or is rejected with a code; nothing crashes (the sanitizer build checks this on Linux).
    const std::string text(kPixelJson);
    std::size_t accepted = 0;
    for (std::size_t n = 0; n <= text.size(); ++n) accepted += parse(std::string_view(text).substr(0, n)).ok() ? 1 : 0;
    CHECK_EQ(accepted, std::size_t{2});  // the whole text, and the text without its final newline
    for (std::size_t i = 0; i < text.size(); ++i) {
        for (const char c : {'\0', '"', '{', '[', '\\', '\xFF', '9'}) {
            std::string mutated = text;
            mutated[i] = c;
            const auto result = parse(mutated);
            if (!result.ok()) CHECK(std::string(burndot::skin_error_code_id(result.error.code)) != "unknown");
        }
    }
}
