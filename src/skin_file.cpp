#include "burndot/skin_file.hpp"

#include "yyjson.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {
namespace {

using Code = SkinErrorCode;

constexpr std::array<const char*, kSkinRoleCount> kRoleKeys = {
    "surface",      "surfaceRaised", "border",    "ink",        "inkMuted",           "accent",
    "focus",        "chartBar",      "success",   "warning",    "error",              "source.claude",
    "source.codex", "source.grok",   "source.pi", "source.dsh", "source.antigravity", "source.gemini",
    "source.copilot", "source.hermes", "source.qwen", "source.kimi", "source.amp", "source.droid", "source.codebuff", "source.cline", "source.goose", "source.opencode", "source.kilo", "source.zcode", "source.openclaw", "source.omp", "source.devin", "source.mux", "source.zed", "source.forge", "source.vibe", "source.minimax", "ballRim",
};

// Contrast rules on the resolved palettes, measured against the built-in BITE and Pixel skins:
// - Text, 4.5:1. Ink and muted ink on both surfaces; the surface colour on the accent (a selected pill
//   or segment is filled with the accent and labelled in the surface colour; this also covers accent
//   text such as "Refreshing" on the surface); error, warning and success, which are drawn as text on
//   the surface (row tags, the ball's "!", the Settings window) and on the raised surface (notices).
// - Non-text, 3:1. The focus ring on both surfaces; each source colour on the surface (row dots and
//   the share bar); the light ball rim on its face and on a white desktop.
// Not checked, because the built-in skins fall below 3:1 by design: border and chartBar (quiet lines
// and bars that never carry meaning alone) and the dark ball rim (BITE keeps its border-coloured
// hairline).
constexpr SkinContrastRule kRules[] = {
    {SkinRole::Ink, SkinRole::Surface, 0, 4.5, true, true},
    {SkinRole::Ink, SkinRole::SurfaceRaised, 0, 4.5, true, true},
    {SkinRole::InkMuted, SkinRole::Surface, 0, 4.5, true, true},
    {SkinRole::InkMuted, SkinRole::SurfaceRaised, 0, 4.5, true, true},
    {SkinRole::Surface, SkinRole::Accent, 0, 4.5, true, true},
    {SkinRole::Error, SkinRole::Surface, 0, 4.5, true, true},
    {SkinRole::Error, SkinRole::SurfaceRaised, 0, 4.5, true, true},
    {SkinRole::Warning, SkinRole::Surface, 0, 4.5, true, true},
    {SkinRole::Warning, SkinRole::SurfaceRaised, 0, 4.5, true, true},
    {SkinRole::Success, SkinRole::Surface, 0, 4.5, true, true},
    {SkinRole::Success, SkinRole::SurfaceRaised, 0, 4.5, true, true},
    {SkinRole::Focus, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::Focus, SkinRole::SurfaceRaised, 0, 3.0, true, true},
    {SkinRole::SourceClaude, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceCodex, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceGrok, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourcePi, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceDsh, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceAntigravity, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceGemini, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceCopilot, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceHermes, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceQwen, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceKimi, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceAmp, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceDroid, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceCodebuff, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceCline, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceGoose, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceOpenCode, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceKilo, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceZCode, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceOpenClaw, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceOmp, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceDevin, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceMux, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceZed, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceForge, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceMistralVibe, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::SourceMiniMax, SkinRole::Surface, 0, 3.0, true, true},
    {SkinRole::BallRim, SkinRole::Surface, 0, 3.0, false, true},
    {SkinRole::BallRim, std::nullopt, 0xFFFFFF, 3.0, false, true},
};

// Decodes one UTF-8 sequence starting at text[i]. Returns its length, or 0 if it is not valid UTF-8
// (truncated, overlong, a surrogate, or above U+10FFFF).
std::size_t utf8_next(std::string_view text, std::size_t i, std::uint32_t& cp) {
    const auto byte = [&](std::size_t k) { return static_cast<unsigned char>(text[k]); };
    const unsigned char b0 = byte(i);
    if (b0 < 0x80) {
        cp = b0;
        return 1;
    }
    std::size_t len = 0;
    std::uint32_t min = 0;
    if ((b0 & 0xE0) == 0xC0) {
        len = 2;
        cp = b0 & 0x1Fu;
        min = 0x80;
    } else if ((b0 & 0xF0) == 0xE0) {
        len = 3;
        cp = b0 & 0x0Fu;
        min = 0x800;
    } else if ((b0 & 0xF8) == 0xF0) {
        len = 4;
        cp = b0 & 0x07u;
        min = 0x10000;
    } else {
        return 0;
    }
    if (text.size() - i < len) return 0;
    for (std::size_t k = 1; k < len; ++k) {
        const unsigned char b = byte(i + k);
        if ((b & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (b & 0x3Fu);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
    return len;
}

bool valid_utf8(std::string_view text) {
    std::uint32_t cp = 0;
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t n = utf8_next(text, i, cp);
        if (n == 0) return false;
        i += n;
    }
    return true;
}

std::string_view str_of(yyjson_val* value) {
    const char* s = yyjson_get_str(value);
    return s ? std::string_view(s, yyjson_get_len(value)) : std::string_view();
}

// A key as it appears in an error path: at most 40 bytes, cut on a code point boundary, with control
// characters shown as '?'. Keys are valid UTF-8 by the time this runs.
std::string shown_key(std::string_view key) {
    std::string out;
    std::uint32_t cp = 0;
    for (std::size_t i = 0; i < key.size();) {
        const std::size_t n = utf8_next(key, i, cp);
        if (n == 0 || out.size() + n > 40) break;
        if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F))
            out += '?';
        else
            out.append(key.substr(i, n));
        i += n;
    }
    return out;
}

std::string join(const std::string& path, std::string_view key) {
    return path.empty() ? std::string(key) : path + "." + std::string(key);
}

SkinParseResult fail(Code code, std::string field = {}) {
    SkinParseResult result;
    result.error.code = code;
    result.error.field = std::move(field);
    return result;
}

// Checks what yyjson does not: depth, duplicate keys, and the UTF-8 of decoded strings. Recursion is
// bounded by kSkinFileMaxDepth.
bool check_tree(yyjson_val* value, int depth, const std::string& path, SkinParseError& error) {
    if (yyjson_is_str(value)) {
        if (valid_utf8(str_of(value))) return true;
        error.code = Code::InvalidUtf8;
        error.field = path;
        return false;
    }
    if (!yyjson_is_ctn(value)) return true;
    if (depth > kSkinFileMaxDepth) {
        error.code = Code::TooDeep;
        error.field = path;
        return false;
    }
    if (yyjson_is_arr(value)) {
        std::size_t index = 0;
        yyjson_val* item = nullptr;
        yyjson_arr_iter it = yyjson_arr_iter_with(value);
        while ((item = yyjson_arr_iter_next(&it))) {
            if (!check_tree(item, depth + 1, path + "[" + std::to_string(index) + "]", error)) return false;
            ++index;
        }
        return true;
    }
    std::vector<std::string_view> keys;
    keys.reserve(yyjson_obj_size(value));
    yyjson_val* key = nullptr;
    yyjson_obj_iter it = yyjson_obj_iter_with(value);
    while ((key = yyjson_obj_iter_next(&it))) {
        const auto name = str_of(key);
        if (!valid_utf8(name)) {
            error.code = Code::InvalidUtf8;
            error.field = path;
            return false;
        }
        keys.push_back(name);
    }
    std::vector<std::string_view> sorted = keys;
    std::sort(sorted.begin(), sorted.end());
    const auto dup = std::adjacent_find(sorted.begin(), sorted.end());
    if (dup != sorted.end()) {
        error.code = Code::DuplicateKey;
        error.field = join(path, shown_key(*dup));
        return false;
    }
    it = yyjson_obj_iter_with(value);
    std::size_t index = 0;
    while ((key = yyjson_obj_iter_next(&it))) {
        if (!check_tree(yyjson_obj_iter_get_val(key), depth + 1, join(path, shown_key(keys[index])), error))
            return false;
        ++index;
    }
    return true;
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::optional<std::uint32_t> parse_color(std::string_view text) {
    if (text.size() != 7 || text[0] != '#') return std::nullopt;
    std::uint32_t rgb = 0;
    for (std::size_t i = 1; i < 7; ++i) {
        const int digit = hex_digit(text[i]);
        if (digit < 0) return std::nullopt;
        rgb = (rgb << 4) | static_cast<std::uint32_t>(digit);
    }
    return rgb;
}

std::string hex_color(std::uint32_t rgb) {
    constexpr char kDigits[] = "0123456789ABCDEF";
    std::string out = "#";
    for (int shift = 20; shift >= 0; shift -= 4) out += kDigits[(rgb >> shift) & 0xFu];
    return out;
}

bool read_palette(yyjson_val* object, const std::string& path, SkinPalette& palette,
                  std::array<bool, kSkinRoleCount>& given, SkinParseError& error) {
    if (!object) return true;
    if (!yyjson_is_obj(object)) {
        error.code = Code::WrongType;
        error.field = path;
        return false;
    }
    yyjson_val* source = yyjson_obj_get(object, "source");
    if (source && !yyjson_is_obj(source)) {
        error.code = Code::WrongType;
        error.field = path + ".source";
        return false;
    }
    for (std::size_t i = 0; i < kSkinRoleCount; ++i) {
        const std::string_view key = kRoleKeys[i];
        yyjson_val* value = nullptr;
        if (key.substr(0, 7) == "source.")
            value = source ? yyjson_obj_getn(source, key.data() + 7, key.size() - 7) : nullptr;
        else
            value = yyjson_obj_getn(object, key.data(), key.size());
        if (!value) continue;
        const std::string field = path + "." + std::string(key);
        if (!yyjson_is_str(value)) {
            error.code = Code::WrongType;
            error.field = field;
            return false;
        }
        const auto rgb = parse_color(str_of(value));
        if (!rgb) {
            error.code = Code::BadColor;
            error.field = field;
            return false;
        }
        palette.rgb[i] = *rgb;
        given[i] = true;
    }
    return true;
}

// Source colours added after skin format 1 was defined. A format-1 file written before such a source
// existed could not choose a colour for it, so its frozen default may clash with the file's own surface.
// Then the role takes the file's muted ink (itself checked at 4.5:1 on the surface) instead of the whole
// skin being rejected. A colour the file does set is checked as usual.
bool added_after_format_one(SkinRole role) { return role > SkinRole::SourceAntigravity && role < SkinRole::BallRim; }

void fit_later_sources(SkinPalette& palette, const std::array<bool, kSkinRoleCount>& given) {
    constexpr double kSourceContrast = 3.0;  // the source rule in kRules
    for (std::size_t i = 0; i < kSkinRoleCount; ++i) {
        const auto role = static_cast<SkinRole>(i);
        if (given[i] || !added_after_format_one(role)) continue;
        if (contrast_ratio(palette[role], palette[SkinRole::Surface]) < kSourceContrast)
            palette.set(role, palette[SkinRole::InkMuted]);
    }
}

bool read_metric(yyjson_val* metrics, const char* key, std::int64_t min, std::int64_t max, float& out,
                 SkinParseError& error) {
    yyjson_val* value = yyjson_obj_get(metrics, key);
    if (!value) return true;
    const std::string field = std::string("metrics.") + key;
    if (!yyjson_is_int(value)) {
        error.code = Code::WrongType;
        error.field = field;
        return false;
    }
    bool in_range = false;
    std::int64_t number = 0;
    if (yyjson_is_sint(value)) {
        number = yyjson_get_sint(value);
        in_range = number >= min && number <= max;
    } else {
        const std::uint64_t u = yyjson_get_uint(value);
        in_range = u <= static_cast<std::uint64_t>(max) && static_cast<std::int64_t>(u) >= min;
        number = in_range ? static_cast<std::int64_t>(u) : 0;
    }
    if (!in_range) {
        error.code = Code::OutOfRange;
        error.field = field;
        error.min = min;
        error.max = max;
        return false;
    }
    out = static_cast<float>(number);
    return true;
}

bool read_mark(yyjson_val* mark, SkinMark& out, SkinParseError& error) {
    if (!mark) return true;
    if (!yyjson_is_obj(mark)) {
        error.code = Code::WrongType;
        error.field = "mark";
        return false;
    }
    yyjson_val* mask = yyjson_obj_get(mark, "mask");
    if (!mask) return true;
    error.field = "mark.mask";
    if (!yyjson_is_arr(mask)) {
        error.code = Code::WrongType;
        return false;
    }
    const std::size_t size = yyjson_arr_size(mask);
    if (size != 8 && size != 16) {
        error.code = Code::BadMaskSize;
        return false;
    }
    SkinMark result;
    result.size = static_cast<int>(size);
    bool any = false;
    for (std::size_t y = 0; y < size; ++y) {
        yyjson_val* row = yyjson_arr_get(mask, y);
        error.field = "mark.mask[" + std::to_string(y) + "]";
        if (!yyjson_is_str(row)) {
            error.code = Code::WrongType;
            return false;
        }
        const auto cells = str_of(row);
        if (cells.find_first_of("\r\n") != std::string_view::npos) {
            error.code = Code::MaskLineBreak;
            return false;
        }
        for (const char c : cells) {
            if (c != '#' && c != '.') {
                error.code = Code::BadMaskCell;
                return false;
            }
        }
        if (cells.size() != size) {
            error.code = Code::BadMaskSize;
            return false;
        }
        std::uint16_t bits = 0;
        for (const char c : cells) bits = static_cast<std::uint16_t>((bits << 1) | (c == '#' ? 1u : 0u));
        result.rows[y] = bits;
        any = any || bits != 0;
    }
    if (!any) {
        error.code = Code::EmptyMask;
        error.field = "mark.mask";
        return false;
    }
    error.field.clear();
    out = result;
    return true;
}

bool trimmed_space(std::uint32_t cp) {
    return cp == 0x20 || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F || cp == 0x205F ||
           cp == 0x3000;
}

bool forbidden_in_name(std::uint32_t cp) {
    return cp < 0x20 || (cp >= 0x7F && cp <= 0x9F) || cp == 0x2028 || cp == 0x2029 || (cp >= 0x202A && cp <= 0x202E) ||
           (cp >= 0x2066 && cp <= 0x2069);
}

// The trimmed name, or nothing if it breaks a rule. The text is valid UTF-8 (checked by check_tree).
std::optional<std::string> clean_name(std::string_view text) {
    std::size_t first = text.size(), last = 0, count = 0;
    std::uint32_t cp = 0;
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t n = utf8_next(text, i, cp);
        if (n == 0 || forbidden_in_name(cp)) return std::nullopt;
        if (!trimmed_space(cp)) {
            if (first == text.size()) first = i;
            last = i + n;
        }
        i += n;
    }
    if (first == text.size()) return std::string();
    const auto kept = text.substr(first, last - first);
    for (std::size_t i = 0; i < kept.size(); ++count) i += utf8_next(kept, i, cp);
    if (count > kSkinNameMaxCodePoints) return std::nullopt;
    return std::string(kept);
}

bool starts_with_ci(std::string_view text, std::size_t at, std::string_view word) {
    if (at > text.size() || text.size() - at < word.size()) return false;
    for (std::size_t i = 0; i < word.size(); ++i) {
        char c = text[at + i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != word[i]) return false;
    }
    return true;
}

// Sorts a yyjson read error into the codes this format promises.
Code read_error_code(std::string_view text, const yyjson_read_err& err) {
    const std::size_t at = std::min(err.pos, text.size());
    if (at < text.size() && text[at] == '/') return Code::Comment;
    std::size_t word = at;
    if (word < text.size() && (text[word] == '-' || text[word] == '+')) ++word;
    if (starts_with_ci(text, word, "nan") || starts_with_ci(text, word, "inf")) return Code::NonFiniteNumber;
    if (err.code == YYJSON_READ_ERROR_INVALID_NUMBER && err.msg &&
        std::string_view(err.msg).find("infinity") != std::string_view::npos)
        return Code::NonFiniteNumber;
    // "\uD800" with no low surrogate after it (or a low one alone) decodes to no valid character.
    if (err.code == YYJSON_READ_ERROR_INVALID_STRING && err.msg &&
        std::string_view(err.msg).find("surrogate") != std::string_view::npos)
        return Code::InvalidUtf8;
    if (err.code == YYJSON_READ_ERROR_UNEXPECTED_CONTENT) return Code::TrailingContent;
    return Code::Syntax;
}

}  // namespace

const char* skin_error_code_id(SkinErrorCode code) {
    switch (code) {
        case Code::TooLarge:
            return "tooLarge";
        case Code::InvalidUtf8:
            return "invalidUtf8";
        case Code::Syntax:
            return "syntax";
        case Code::TrailingContent:
            return "trailingContent";
        case Code::Comment:
            return "comment";
        case Code::NonFiniteNumber:
            return "nonFiniteNumber";
        case Code::NotAnObject:
            return "notAnObject";
        case Code::TooDeep:
            return "tooDeep";
        case Code::DuplicateKey:
            return "duplicateKey";
        case Code::WrongType:
            return "wrongType";
        case Code::MissingFormat:
            return "missingFormat";
        case Code::UnknownFormat:
            return "unknownFormat";
        case Code::UnknownStyle:
            return "unknownStyle";
        case Code::BadColor:
            return "badColor";
        case Code::OutOfRange:
            return "outOfRange";
        case Code::BadMaskSize:
            return "badMaskSize";
        case Code::BadMaskCell:
            return "badMaskCell";
        case Code::MaskLineBreak:
            return "maskLineBreak";
        case Code::EmptyMask:
            return "emptyMask";
        case Code::BadName:
            return "badName";
        case Code::LowContrast:
            return "lowContrast";
    }
    return "unknown";
}

const char* skin_role_key(SkinRole role) {
    const auto index = static_cast<std::size_t>(role);
    return index < kRoleKeys.size() ? kRoleKeys[index] : "";
}

std::span<const SkinContrastRule> skin_contrast_rules() { return kRules; }

Skin skin_format_v1_defaults() {
    // BITE as of skin format 1. Do not edit to follow builtin_skin(): a skin file that leaves a field
    // out means this value, forever. tests/test_skin_file.cpp compares it with builtin_skin().
    Skin skin;
    skin.style = SkinStyle::Smooth;
    auto& dark = skin.dark;
    dark.set(SkinRole::Surface, 0x191B1D);
    dark.set(SkinRole::SurfaceRaised, 0x24272A);
    dark.set(SkinRole::Border, 0x42464A);
    dark.set(SkinRole::Ink, 0xF4F4F2);
    dark.set(SkinRole::InkMuted, 0xA8A8A8);
    dark.set(SkinRole::Accent, 0xF09662);
    dark.set(SkinRole::Focus, 0xF4F4F2);
    dark.set(SkinRole::ChartBar, 0x5A5E63);
    dark.set(SkinRole::Success, 0x70C59A);
    dark.set(SkinRole::Warning, 0xEDBD65);
    dark.set(SkinRole::Error, 0xFF938C);
    dark.set(SkinRole::SourceClaude, 0xDB9875);
    dark.set(SkinRole::SourceCodex, 0x65BBA4);
    dark.set(SkinRole::SourceGrok, 0xA49CDD);
    dark.set(SkinRole::SourcePi, 0x75B9D9);
    dark.set(SkinRole::SourceDsh, 0xD397B5);
    dark.set(SkinRole::SourceAntigravity, 0xA9C46C);
    dark.set(SkinRole::SourceGemini, 0x8FA8F0);
    dark.set(SkinRole::SourceCopilot, 0xC98AE6);
    dark.set(SkinRole::SourceHermes, 0xD8B36A);
    dark.set(SkinRole::SourceQwen, 0x7FC77A);
    dark.set(SkinRole::SourceKimi, 0xEE6F84);
    dark.set(SkinRole::SourceAmp, 0xDB7BDB);
    dark.set(SkinRole::SourceDroid, 0xDCD35A);
    dark.set(SkinRole::SourceCodebuff, 0x5ED0E0);
    dark.set(SkinRole::SourceCline, 0x4FD08C);
    dark.set(SkinRole::SourceGoose, 0xC8E04A);
    dark.set(SkinRole::SourceOpenCode, 0xA8B8C8);
    dark.set(SkinRole::SourceKilo, 0xF2A65A);
    dark.set(SkinRole::SourceZCode, 0x7FA0FF);
    dark.set(SkinRole::SourceOpenClaw, 0xFF8A70);
    dark.set(SkinRole::SourceOmp, 0x8870EA);
    dark.set(SkinRole::SourceDevin, 0xB47800);
    dark.set(SkinRole::SourceMux, 0xF53D3D);
    dark.set(SkinRole::SourceZed, 0xE8E8E8);
    dark.set(SkinRole::SourceForge, 0x62F53D);
    dark.set(SkinRole::SourceMistralVibe, 0xF53D9F);
    dark.set(SkinRole::SourceMiniMax, 0xDE4E5A);
    dark.set(SkinRole::BallRim, 0x42464A);
    auto& light = skin.light;
    light.set(SkinRole::Surface, 0xF8F8F7);
    light.set(SkinRole::SurfaceRaised, 0xFFFFFF);
    light.set(SkinRole::Border, 0xD1D3D4);
    light.set(SkinRole::Ink, 0x202224);
    light.set(SkinRole::InkMuted, 0x545454);
    light.set(SkinRole::Accent, 0x974419);
    light.set(SkinRole::Focus, 0x202224);
    light.set(SkinRole::ChartBar, 0xBFC3C7);
    light.set(SkinRole::Success, 0x236644);
    light.set(SkinRole::Warning, 0x805500);
    light.set(SkinRole::Error, 0xA32F31);
    light.set(SkinRole::SourceClaude, 0xA45431);
    light.set(SkinRole::SourceCodex, 0x297864);
    light.set(SkinRole::SourceGrok, 0x6858A3);
    light.set(SkinRole::SourcePi, 0x35718C);
    light.set(SkinRole::SourceDsh, 0x965476);
    light.set(SkinRole::SourceAntigravity, 0x56702A);
    light.set(SkinRole::SourceGemini, 0x3D5BB5);
    light.set(SkinRole::SourceCopilot, 0x8B3DAE);
    light.set(SkinRole::SourceHermes, 0x7A5A12);
    light.set(SkinRole::SourceQwen, 0x2F7A3A);
    light.set(SkinRole::SourceKimi, 0xA82A45);
    light.set(SkinRole::SourceAmp, 0x962E96);
    light.set(SkinRole::SourceDroid, 0x6B6413);
    light.set(SkinRole::SourceCodebuff, 0x16707C);
    light.set(SkinRole::SourceCline, 0x1B7046);
    light.set(SkinRole::SourceGoose, 0x5A6B00);
    light.set(SkinRole::SourceOpenCode, 0x4A5A6A);
    light.set(SkinRole::SourceKilo, 0x8A4A10);
    light.set(SkinRole::SourceZCode, 0x2A4BB0);
    light.set(SkinRole::SourceOpenClaw, 0xB03A20);
    light.set(SkinRole::SourceOmp, 0x3216A0);
    light.set(SkinRole::SourceDevin, 0xB9730F);
    light.set(SkinRole::SourceMux, 0x7E0707);
    light.set(SkinRole::SourceZed, 0x2B2B2B);
    light.set(SkinRole::SourceForge, 0x269B08);
    light.set(SkinRole::SourceMistralVibe, 0x7E0746);
    light.set(SkinRole::SourceMiniMax, 0x720024);
    light.set(SkinRole::BallRim, 0x8A8D90);
    skin.metrics = {8, 4, 1};
    skin.mark = SkinMark{};
    return skin;
}

SkinParseResult parse_skin_json(std::string_view text) {
    if (text.size() > kSkinFileMaxBytes) return fail(Code::TooLarge);
    // Offsets in errors count from the start of the file, so a skipped byte order mark is added back.
    std::size_t mark = 0;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        mark = 3;
    text.remove_prefix(mark);
    if (!valid_utf8(text)) return fail(Code::InvalidUtf8);
    if (text.empty()) {
        auto result = fail(Code::Syntax);
        result.error.offset = mark;
        return result;
    }

    // A fixed pool of the size yyjson says this input can need at most: reading allocates nothing else,
    // so memory stays bounded by the 32 KiB input limit whatever the text holds.
    const std::size_t pool_size = yyjson_read_max_memory_usage(text.size(), YYJSON_READ_NOFLAG);
    const auto pool = std::make_unique_for_overwrite<unsigned char[]>(pool_size);
    yyjson_alc alc;
    if (!yyjson_alc_pool_init(&alc, pool.get(), pool_size)) return fail(Code::Syntax);
    yyjson_read_err err{};
    // Without YYJSON_READ_INSITU yyjson does not write to the input, so the cast is safe.
    yyjson_doc* doc = yyjson_read_opts(const_cast<char*>(text.data()), text.size(), YYJSON_READ_NOFLAG, &alc, &err);
    if (!doc) {
        auto result = fail(read_error_code(text, err));
        result.error.offset = mark + err.pos;
        return result;
    }
    struct Free {
        yyjson_doc* doc;
        ~Free() { yyjson_doc_free(doc); }
    } free_doc{doc};

    yyjson_val* root = yyjson_doc_get_root(doc);
    if (!yyjson_is_obj(root)) return fail(Code::NotAnObject);
    SkinParseResult result;
    if (!check_tree(root, 1, std::string(), result.error)) return result;

    yyjson_val* format = yyjson_obj_get(root, "skinFormat");
    if (!format) return fail(Code::MissingFormat, "skinFormat");
    const bool format_one = (yyjson_is_uint(format) && yyjson_get_uint(format) == 1) ||
                            (yyjson_is_sint(format) && yyjson_get_sint(format) == 1);
    if (!format_one) return fail(Code::UnknownFormat, "skinFormat");

    SkinFile file;
    file.skin = skin_format_v1_defaults();
    Skin& skin = file.skin;

    if (yyjson_val* name = yyjson_obj_get(root, "name")) {
        if (!yyjson_is_str(name)) return fail(Code::WrongType, "name");
        auto cleaned = clean_name(str_of(name));
        if (!cleaned) return fail(Code::BadName, "name");
        file.name = std::move(*cleaned);
    }
    if (yyjson_val* style = yyjson_obj_get(root, "style")) {
        if (!yyjson_is_str(style)) return fail(Code::WrongType, "style");
        const auto value = str_of(style);
        if (value == "smooth")
            skin.style = SkinStyle::Smooth;
        else if (value == "pixel")
            skin.style = SkinStyle::Pixel;
        else
            return fail(Code::UnknownStyle, "style");
    }
    std::array<bool, kSkinRoleCount> dark_given{};
    std::array<bool, kSkinRoleCount> light_given{};
    if (!read_palette(yyjson_obj_get(root, "dark"), "dark", skin.dark, dark_given, result.error)) return result;
    if (!read_palette(yyjson_obj_get(root, "light"), "light", skin.light, light_given, result.error)) return result;
    if (yyjson_val* metrics = yyjson_obj_get(root, "metrics")) {
        if (!yyjson_is_obj(metrics)) return fail(Code::WrongType, "metrics");
        if (!read_metric(metrics, "cardRadius", 0, 16, skin.metrics.card_radius, result.error) ||
            !read_metric(metrics, "controlRadius", 0, 8, skin.metrics.control_radius, result.error) ||
            !read_metric(metrics, "ballRimWidth", 1, 3, skin.metrics.ball_rim_width, result.error))
            return result;
    }
    if (!read_mark(yyjson_obj_get(root, "mark"), skin.mark, result.error)) return result;

    fit_later_sources(skin.dark, dark_given);
    fit_later_sources(skin.light, light_given);
    for (const auto& rule : kRules) {
        for (const bool dark : {true, false}) {
            if (dark ? !rule.dark : !rule.light) continue;
            const SkinPalette& palette = dark ? skin.dark : skin.light;
            const std::string theme = dark ? "dark." : "light.";
            const std::uint32_t background = rule.background ? palette[*rule.background] : rule.fixed_rgb;
            const double ratio = contrast_ratio(palette[rule.foreground], background);
            if (ratio >= rule.ratio) continue;
            auto failed = fail(Code::LowContrast, theme + skin_role_key(rule.foreground));
            failed.error.other_field =
                rule.background ? theme + skin_role_key(*rule.background) : hex_color(rule.fixed_rgb);
            failed.error.required = rule.ratio;
            failed.error.measured = ratio;
            return failed;
        }
    }
    result.skin = std::move(file);
    return result;
}

}  // namespace burndot
