#include "burndot/ball_readout.hpp"
#include "burndot/paths.hpp"
#include "burndot/settings.hpp"
#include "burndot/skin.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#include <climits>
#endif

namespace burndot {
namespace {

std::string trim(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    std::size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t')) ++start;
    return text.substr(start);
}

std::filesystem::path pointer_file() {
    const auto exe = executable_path();
    if (exe.empty()) return {};
    return exe.parent_path() / "burndot-home.txt";
}

}  // namespace

std::string path_to_utf8(const std::filesystem::path& path) {
#if defined(_WIN32)
    // The Win32 call replaces an unpaired surrogate instead of throwing like path::u8string() can.
    const std::wstring& wide = path.native();
    if (wide.empty()) return {};
    const int size =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), size, nullptr, nullptr);
    return out;
#else
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
#endif
}

std::filesystem::path path_from_utf8(std::string_view text) {
#if defined(_WIN32)
    // Invalid UTF-8 becomes U+FFFD instead of throwing like path(std::u8string) can.
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return std::filesystem::path(std::move(wide));
#else
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
#endif
}

std::filesystem::path executable_path() {
#if defined(_WIN32)
    wchar_t buffer[32768];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, 32768);
    if (length == 0 || length >= 32768) return {};
    return std::filesystem::path(buffer);
#else
    char buffer[PATH_MAX];
    const ssize_t length = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length < 0) return {};
    buffer[length] = '\0';
    return std::filesystem::path(buffer);
#endif
}

std::filesystem::path portable_data_dir() {
    const auto exe = executable_path();
    if (exe.empty()) return {};
    return exe.parent_path() / "burndot-data";
}

std::string single_instance_name(const std::filesystem::path& program_dir) {
    std::string text = path_to_utf8(program_dir);
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c == '/') c = '\\';
    }
    while (text.size() > 1 && text.back() == '\\') text.pop_back();
    // FNV-1a: kernel object names allow no backslash after the namespace, so the path is hashed.
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string name = "Local\\BurnDot-";
    for (int shift = 60; shift >= 0; shift -= 4) name += kHex[(hash >> shift) & 0xF];
    return name;
}

std::filesystem::path read_saved_data_dir() {
    const auto file = pointer_file();
    if (file.empty()) return {};
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) return {};
    std::ifstream input(file, std::ios::binary);
    if (!input) return {};
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string text = trim(buffer.str());
    if (text.empty()) return {};
    if (text == "portable") return portable_data_dir();
    return path_from_utf8(text);
}

bool write_saved_data_dir(const std::filesystem::path& dir, std::string& error) {
    const auto file = pointer_file();
    if (file.empty()) {
        error = "Could not find the program path, so the data folder cannot be remembered";
        return false;
    }
    const std::string text =
        !portable_data_dir().empty() && dir == portable_data_dir() ? "portable\n" : path_to_utf8(dir) + "\n";
    std::string write_error;
    if (!write_file_atomic(file, text, write_error)) {
        error = "Could not write " + path_to_utf8(file) + ". Choose a writable program folder or portable mode.";
        return false;
    }
    return true;
}

std::string language_for_locale(std::string_view locale_name) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    const bool zh =
        locale_name.size() >= 2 && lower(locale_name[0]) == 'z' && lower(locale_name[1]) == 'h' &&
        (locale_name.size() == 2 || locale_name[2] == '-' || locale_name[2] == '_' || locale_name[2] == '.');
    return zh ? "zh" : "en";
}

Settings load_settings(const std::filesystem::path& data_dir, std::string_view default_language) {
    Settings settings;
    const std::string fallback = default_language == "zh" ? "zh" : "en";
    settings.language = fallback;
    if (data_dir.empty()) return settings;
    const auto file = data_dir / "settings.json";
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) return settings;
    std::ifstream input(file, std::ios::binary);
    if (!input) return settings;
    std::ostringstream buffer;
    buffer << input.rdbuf();
    YyDoc doc = parse_json(buffer.str());
    yyjson_val* root = doc.root();
    if (!root || !yyjson_is_obj(root)) return settings;
    if (const char* language = jstr(root, "language")) settings.language = language;
    if (const char* mode = jstr(root, "costMode")) settings.cost_mode = mode;
    if (const char* zone = jstr(root, "timezone")) settings.timezone = zone;
    if (const char* week = jstr(root, "startOfWeek")) settings.start_of_week = week;
    if (auto x = jint_key(root, "ballX")) settings.ball_x = static_cast<int>(*x);
    if (auto y = jint_key(root, "ballY")) settings.ball_y = static_cast<int>(*y);
    if (yyjson_obj_get(root, "alwaysOnTop")) settings.always_on_top = jbool(root, "alwaysOnTop");
    // "opacity" (0.5.x and earlier) was the tucked ball only, and 100 was its default, not a choice: carry over
    // a value below 100 and let an untouched 100 take the new idle default.
    if (auto idle = jint_key(root, "idleOpacity")) {
        settings.opacity_percent = std::clamp(static_cast<int>(*idle), 40, 100);
    } else if (auto opacity = jint_key(root, "opacity")) {
        const int value = std::clamp(static_cast<int>(*opacity), 40, 100);
        if (value < 100) settings.opacity_percent = value;
    }
    if (const char* face = jstr(root, "ballFace")) settings.ball_face = face;
    if (auto sources = jint_key(root, "ballSources")) {
        int value = static_cast<int>(*sources);
        if (value < 0) value = 0;
        if (value > kAllSourceMask) value = kAllSourceMask;
        settings.ball_sources = value;
    }
    if (yyjson_obj_get(root, "excludeCnHolidays")) settings.exclude_cn_holidays = jbool(root, "excludeCnHolidays");
    settings.antigravity_quota = jbool(root, "antigravityQuota");
    settings.codex_quota = jbool(root, "codexQuota");
    settings.claude_quota = jbool(root, "claudeQuota");
    if (const char* theme = jstr(root, "theme")) settings.theme = theme;
    settings.theme = theme_choice_name(theme_choice_from_name(settings.theme));
    if (const char* skin = jstr(root, "skin")) settings.skin = skin;
    settings.skin = normalize_skin_setting(settings.skin);
    if (ball_face_from_name(settings.ball_face) == BallFace::TodayCost && settings.ball_face != "todayCost") {
        settings.ball_face = "todayCost";
    }
    if (settings.language != "en" && settings.language != "zh") settings.language = fallback;
    CostMode mode;
    if (!cost_mode_from_name(settings.cost_mode, mode)) settings.cost_mode = "auto";
    int week = 0;
    if (!parse_week_start(settings.start_of_week, week)) settings.start_of_week = "monday";
    return settings;
}

bool save_settings(const std::filesystem::path& data_dir, const Settings& settings, std::string& error) {
    if (data_dir.empty()) {
        error = "No data folder is selected, so settings were not written";
        return false;
    }
    std::error_code fs_error;
    std::filesystem::create_directories(data_dir, fs_error);
    if (fs_error) {
        error = "Could not create the data folder";
        return false;
    }
    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val* root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_obj_add_strcpy(doc, root, "language", settings.language.c_str());
    yyjson_mut_obj_add_strcpy(doc, root, "costMode", settings.cost_mode.c_str());
    yyjson_mut_obj_add_strcpy(doc, root, "timezone", settings.timezone.c_str());
    yyjson_mut_obj_add_strcpy(doc, root, "startOfWeek", settings.start_of_week.c_str());
    if (settings.ball_x) yyjson_mut_obj_add_int(doc, root, "ballX", *settings.ball_x);
    if (settings.ball_y) yyjson_mut_obj_add_int(doc, root, "ballY", *settings.ball_y);
    yyjson_mut_obj_add_bool(doc, root, "alwaysOnTop", settings.always_on_top);
    yyjson_mut_obj_add_int(doc, root, "idleOpacity", std::clamp(settings.opacity_percent, 40, 100));
    yyjson_mut_obj_add_strcpy(doc, root, "ballFace", ball_face_name(ball_face_from_name(settings.ball_face)));
    int sources = settings.ball_sources;
    if (sources < 0) sources = 0;
    if (sources > kAllSourceMask) sources = kAllSourceMask;
    yyjson_mut_obj_add_int(doc, root, "ballSources", sources);
    yyjson_mut_obj_add_bool(doc, root, "excludeCnHolidays", settings.exclude_cn_holidays);
    yyjson_mut_obj_add_bool(doc, root, "antigravityQuota", settings.antigravity_quota);
    yyjson_mut_obj_add_bool(doc, root, "codexQuota", settings.codex_quota);
    yyjson_mut_obj_add_bool(doc, root, "claudeQuota", settings.claude_quota);
    yyjson_mut_obj_add_strcpy(doc, root, "theme", theme_choice_name(theme_choice_from_name(settings.theme)));
    yyjson_mut_obj_add_strcpy(doc, root, "skin", normalize_skin_setting(settings.skin).c_str());
    size_t length = 0;
    char* written = yyjson_mut_write(doc, YYJSON_WRITE_PRETTY, &length);
    yyjson_mut_doc_free(doc);
    if (!written) {
        error = "Could not encode settings";
        return false;
    }
    const std::string_view text(written, length);
    std::string write_error;
    const bool saved = write_file_atomic(data_dir / "settings.json", text, write_error);
    std::free(written);
    if (!saved) {
        error = "Could not write settings.json";
        return false;
    }
    return true;
}

}  // namespace burndot
