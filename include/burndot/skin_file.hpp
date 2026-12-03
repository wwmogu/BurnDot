#pragma once

// Reads the text of a skin.json document into a Skin. Pure: text in, a Skin or one error out. No file
// access, no OS headers. Reading the file from the data folder and showing the error are elsewhere.
//
// Format version 1:
//
//   {
//     "skinFormat": 1,
//     "name": "Coal",
//     "style": "pixel",
//     "dark":  { "surface": "#202522", "accent": "#FFA667", "source": { "claude": "#DB9875" } },
//     "light": { "surface": "#F5F2E8", "accent": "#944019", "ballRim": "#8C8778" },
//     "metrics": { "cardRadius": 2, "controlRadius": 0, "ballRimWidth": 2 },
//     "mark": { "mask": ["..###...", ".####...", "#####..#", "########",
//                        "########", "########", ".######.", "..####.."] }
//   }
//
// Rules:
// - The text is at most kSkinFileMaxBytes (32 KiB) bytes, counted before anything is skipped.
// - One leading UTF-8 byte order mark (EF BB BF) is skipped, because Notepad and other Windows editors
//   may write one. Everything else must be valid UTF-8: no overlong forms, no encoded surrogates,
//   nothing above U+10FFFF. Every string value and key, after its escapes are decoded, must be valid
//   UTF-8 too, so a "\uD800" escape on its own is rejected.
// - Strict JSON (RFC 8259): no comments, no trailing commas, no NaN or Infinity, no number that
//   overflows a double (1e999), nothing but whitespace after the document. The root is an object.
//   Containers nest at most kSkinFileMaxDepth (8) deep, the root object being depth 1. No object, in
//   any part of the document, has the same key twice (keys are compared after decoding escapes).
// - "skinFormat" is required and is the integer 1. 2, "1" and 1.0 are unknown formats.
// - "style" is "smooth" (the default) or "pixel".
// - "dark" and "light" are objects. Their keys are surface, surfaceRaised, border, ink, inkMuted,
//   accent, focus, chartBar, success, warning, error, ballRim, and "source", an object with claude,
//   codex, grok, pi and dsh. A colour is a string of exactly "#RRGGBB": six hex digits in either case,
//   no alpha, no short form, no names.
// - "metrics" is an object with cardRadius 0..16, controlRadius 0..8 and ballRimWidth 1..3, in DIPs.
//   Each is a JSON integer: 2.0, 2.5 and "2" are the wrong type. A value out of range is rejected, not
//   clamped, and the error carries the bounds.
// - "mark" is an object; "mark.mask" is an array of 8 strings of 8 cells or 16 strings of 16 cells,
//   '#' on and '.' off, with at least one cell on. A row holding a line break is rejected. A missing
//   "mark" or "mark.mask" means the BITE mark, for a pixel-style skin too.
// - "name" is an optional display string. Leading and trailing spaces (U+0020, U+00A0, U+1680,
//   U+2000..U+200A, U+202F, U+205F, U+3000) are trimmed; what is left is at most 40 code points and
//   holds no control characters (U+0000..U+001F, U+007F..U+009F), line or paragraph separators
//   (U+2028, U+2029) or bidirectional controls (U+202A..U+202E, U+2066..U+2069). An empty name after
//   trimming means no name.
// - Keys this format does not know are ignored at every level, so a later version can add fields.
//   They still count for the size, depth, duplicate-key and UTF-8 rules.
// - A field left out takes its value from skin_format_v1_defaults(): a frozen copy of BITE as it was
//   when format 1 was defined, so a later change to the built-in BITE cannot change what an existing
//   skin file means.
// - The resolved dark and light palettes must meet the contrast rules in skin_contrast_rules(); a skin
//   that fails one is rejected as a whole, and the error names both colours of the failing pair.

#include "burndot/skin.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace burndot {

inline constexpr std::size_t kSkinFileMaxBytes = 32768;
inline constexpr int kSkinFileMaxDepth = 8;
inline constexpr std::size_t kSkinNameMaxCodePoints = 40;

// Stable reasons a skin.json is rejected. The values are not stored anywhere; skin_error_code_id()
// gives each a stable text id for messages and logs.
enum class SkinErrorCode : std::uint8_t {
    TooLarge,         // over kSkinFileMaxBytes
    InvalidUtf8,      // the text, or a decoded string or key (field names it), is not valid UTF-8
    Syntax,           // not JSON (offset says where), including empty text
    TrailingContent,  // something other than whitespace after the document
    Comment,          // a // or /* comment
    NonFiniteNumber,  // NaN, Infinity, or a number that overflows a double
    NotAnObject,      // the root is not an object
    TooDeep,          // containers nested deeper than kSkinFileMaxDepth
    DuplicateKey,     // an object has the key in field twice
    WrongType,        // field has the wrong JSON type
    MissingFormat,    // no skinFormat
    UnknownFormat,    // skinFormat is not the integer 1
    UnknownStyle,     // style is not "smooth" or "pixel"
    BadColor,         // field is not "#RRGGBB"
    OutOfRange,       // field is outside [min, max]
    BadMaskSize,      // mark.mask does not have 8 or 16 rows, or a row is not as long as the mask is tall
    BadMaskCell,      // a mark.mask row holds something other than '#' and '.'
    MaskLineBreak,    // a mark.mask row holds '\r' or '\n'
    EmptyMask,        // no cell of mark.mask is on
    BadName,          // name is too long or holds a forbidden character
    LowContrast,      // field on other_field is below the required ratio
};

const char* skin_error_code_id(SkinErrorCode code);

struct SkinParseError {
    SkinErrorCode code = SkinErrorCode::Syntax;
    // Dotted path of the field at fault, such as "dark.inkMuted", "metrics.cardRadius" or
    // "mark.mask[3]". Empty for errors about the whole text. Keys outside the format are shown cut to
    // 40 bytes, with control characters replaced by '?'.
    std::string field;
    // Byte offset from the start of the text, a skipped byte order mark included (0 is the first byte),
    // for Syntax, TrailingContent, Comment, NonFiniteNumber.
    std::size_t offset = 0;
    std::int64_t min = 0;  // OutOfRange: the allowed bounds
    std::int64_t max = 0;
    // LowContrast: the other colour of the pair ("dark.surface", or "#FFFFFF" for a white desktop),
    // the ratio required and the ratio measured.
    std::string other_field;
    double required = 0;
    double measured = 0;
};

struct SkinFile {
    Skin skin;
    std::string name;  // trimmed; empty when the file gives none
};

struct SkinParseResult {
    std::optional<SkinFile> skin;
    SkinParseError error;  // meaningful only when skin is empty
    bool ok() const { return skin.has_value(); }
};

SkinParseResult parse_skin_json(std::string_view text);

// The values a format 1 skin starts from. Frozen: they equal BITE as it was when format 1 was
// defined, and must not follow later changes to builtin_skin().
Skin skin_format_v1_defaults();

// One contrast rule: `foreground` against `background` (or against the fixed colour `fixed_rgb` when
// background is empty) must reach `ratio`, in the dark palette, the light one, or both.
struct SkinContrastRule {
    SkinRole foreground;
    std::optional<SkinRole> background;
    std::uint32_t fixed_rgb;
    double ratio;
    bool dark;
    bool light;
};

std::span<const SkinContrastRule> skin_contrast_rules();

// The key a role has in a palette object, such as "inkMuted" or "source.claude".
const char* skin_role_key(SkinRole role);

}  // namespace burndot
