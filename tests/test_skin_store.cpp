#include "test_runner.hpp"

#include "burndot/settings.hpp"
#include "burndot/skin.hpp"
#include "burndot/skin_file.hpp"
#include "burndot/skin_store.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <winioctl.h>
#endif

namespace {

namespace fs = std::filesystem;
using burndot::SkinStoreError;

static_assert(burndot::valid_local_skin_id("coal"));
static_assert(burndot::valid_local_skin_id("a-b_9"));
static_assert(burndot::valid_local_skin_id("com10"));
static_assert(!burndot::valid_local_skin_id("com1"));
static_assert(burndot::local_skin_id("local:coal") == "coal");
static_assert(burndot::local_skin_id("local:Coal").empty());
static_assert(burndot::local_skin_id("coal").empty());

fs::path scratch(const char* name) {
    auto path = fs::temp_directory_path() / (std::string("burndot-skins-") + name);
    std::error_code error;
    fs::remove_all(path, error);
    fs::create_directories(path);
    return path;
}

void write_file(const fs::path& path, const std::string& body) {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << body;
    output.close();
    CHECK(output);
}

std::string read_file(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream text;
    text << input.rdbuf();
    return text.str();
}

fs::path example_data_dir() { return fs::path(BURNDOT_SOURCE_DIR) / "docs" / "examples"; }

std::string example_text() { return read_file(example_data_dir() / "skins" / "pixel" / "skin.json"); }

const char* kMinimal = R"({"skinFormat":1,"name":"Coal"})";

SkinStoreError store_error(const fs::path& data, std::string_view id) {
    const auto result = burndot::load_local_skin(data, id);
    CHECK(!result.ok());
    return result.error.store;
}

std::string error_path(const fs::path& data, std::string_view id) {
    return burndot::load_local_skin(data, id).error.path;
}

// Links. A directory link is a junction on Windows (no privilege needed) and a symlink elsewhere. File
// symlinks on Windows need Developer Mode or a privilege; without it the case is skipped with a note.
bool make_directory_link(const fs::path& link, const fs::path& target) {
#if defined(_WIN32)
    fs::create_directory(link);
    HANDLE handle = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const std::wstring print = fs::absolute(target).wstring();
    const std::wstring substitute = L"\\??\\" + print;
    // REPARSE_DATA_BUFFER's MountPointReparseBuffer: tag, data length, reserved, then four offsets and
    // lengths in bytes, then the substitute and print names, each with a terminating NUL.
    const std::size_t names = (substitute.size() + 1 + print.size() + 1) * sizeof(wchar_t);
    std::vector<unsigned char> buffer(8 + 8 + names, 0);
    const auto put16 = [&](std::size_t at, std::size_t value) {
        buffer[at] = static_cast<unsigned char>(value & 0xFF);
        buffer[at + 1] = static_cast<unsigned char>((value >> 8) & 0xFF);
    };
    const DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
    for (int i = 0; i < 4; ++i)
        buffer[static_cast<std::size_t>(i)] = static_cast<unsigned char>((tag >> (8 * i)) & 0xFF);
    put16(4, 8 + names);
    put16(8, 0);
    put16(10, substitute.size() * sizeof(wchar_t));
    put16(12, (substitute.size() + 1) * sizeof(wchar_t));
    put16(14, print.size() * sizeof(wchar_t));
    std::memcpy(buffer.data() + 16, substitute.c_str(), (substitute.size() + 1) * sizeof(wchar_t));
    std::memcpy(buffer.data() + 16 + (substitute.size() + 1) * sizeof(wchar_t), print.c_str(),
                (print.size() + 1) * sizeof(wchar_t));
    DWORD returned = 0;
    const BOOL ok = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, buffer.data(), static_cast<DWORD>(buffer.size()),
                                    nullptr, 0, &returned, nullptr);
    CloseHandle(handle);
    return ok != FALSE;
#else
    std::error_code error;
    fs::create_directory_symlink(target, link, error);
    return !error;
#endif
}

bool make_file_link(const fs::path& link, const fs::path& target) {
    std::error_code error;
    fs::create_symlink(target, link, error);
    if (error)
        std::printf("  note: file symlinks cannot be created here (%s); that case is skipped\n",
                    error.message().c_str());
    return !error;
}

void remove_link(const fs::path& link) {
    std::error_code error;
    fs::remove(link, error);
}

TEST(skin_store_loads_a_skin_from_its_folder) {
    const auto data = scratch("load");
    write_file(data / "skins" / "coal" / "skin.json", kMinimal);
    const auto result = burndot::load_local_skin(data, "coal");
    CHECK(result.ok());
    CHECK_EQ(result.skin->name, std::string("Coal"));
    CHECK(result.skin->skin == burndot::skin_format_v1_defaults());
    // Nothing was written: the folder holds exactly what the test put there.
    std::size_t entries = 0;
    for (const auto& entry : fs::recursive_directory_iterator(data)) {
        (void)entry;
        ++entries;
    }
    CHECK_EQ(entries, 3u);
    fs::remove_all(data);
}

TEST(skin_example_file_is_the_builtin_pixel_skin) {
    // docs/examples is laid out like a data folder, so the shipped example loads through the store.
    const auto result = burndot::load_local_skin(example_data_dir(), "pixel");
    CHECK(result.ok());
    if (!result.ok()) return;
    CHECK(result.skin->skin == burndot::pixel_skin());
    CHECK_EQ(result.skin->name, std::string("Pixel"));
    const auto parsed = burndot::parse_skin_json(example_text());
    CHECK(parsed.ok());
    CHECK(parsed.ok() && parsed.skin->skin == burndot::pixel_skin());
    CHECK(burndot::list_local_skins(example_data_dir()) == std::vector<std::string>{"pixel"});
}

TEST(skin_store_size_limit_is_read_from_the_file) {
    const auto data = scratch("size");
    std::string body = kMinimal;
    body.append(burndot::kSkinFileMaxBytes - body.size(), ' ');
    write_file(data / "skins" / "edge" / "skin.json", body);
    CHECK(burndot::load_local_skin(data, "edge").ok());
    write_file(data / "skins" / "big" / "skin.json", body + " ");
    CHECK(store_error(data, "big") == SkinStoreError::TooLarge);
    CHECK_EQ(error_path(data, "big"), std::string("skins/big/skin.json"));
    write_file(data / "skins" / "huge" / "skin.json", std::string(1 << 20, ' '));
    CHECK(store_error(data, "huge") == SkinStoreError::TooLarge);
    fs::remove_all(data);
}

TEST(skin_store_missing_parts) {
    const auto data = scratch("missing");
    CHECK(store_error(data, "coal") == SkinStoreError::NotFound);
    CHECK_EQ(error_path(data, "coal"), std::string("skins"));
    CHECK(burndot::list_local_skins(data).empty());
    // Looking does not create the skins folder.
    CHECK(!fs::exists(data / "skins"));
    fs::create_directories(data / "skins");
    CHECK(store_error(data, "coal") == SkinStoreError::NotFound);
    CHECK_EQ(error_path(data, "coal"), std::string("skins/coal"));
    fs::create_directories(data / "skins" / "coal");
    CHECK(store_error(data, "coal") == SkinStoreError::NotFound);
    CHECK_EQ(error_path(data, "coal"), std::string("skins/coal/skin.json"));
    CHECK(store_error(data / "nowhere", "coal") == SkinStoreError::NotFound);
    CHECK(store_error(fs::path(), "coal") == SkinStoreError::NoDataFolder);
    CHECK(burndot::list_local_skins(fs::path()).empty());
    fs::remove_all(data);
}

TEST(skin_store_refuses_wrong_kinds) {
    const auto data = scratch("kinds");
    fs::create_directories(data / "skins" / "coal" / "skin.json");
    CHECK(store_error(data, "coal") == SkinStoreError::NotARegularFile);
    write_file(data / "skins" / "flat", kMinimal);
    CHECK(store_error(data, "flat") == SkinStoreError::NotADirectory);
    CHECK_EQ(error_path(data, "flat"), std::string("skins/flat"));
    const auto other = scratch("kinds-file");
    write_file(other / "skins", kMinimal);
    CHECK(store_error(other, "coal") == SkinStoreError::NotADirectory);
    CHECK(burndot::list_local_skins(other).empty());
    fs::remove_all(data);
    fs::remove_all(other);
}

TEST(skin_store_refuses_links) {
    const auto data = scratch("links");
    const auto outside = scratch("links-outside");
    write_file(outside / "coal" / "skin.json", kMinimal);
    write_file(outside / "skins" / "coal" / "skin.json", kMinimal);

    // <id> is a link to a folder outside the data folder.
    fs::create_directories(data / "skins");
    CHECK(make_directory_link(data / "skins" / "coal", outside / "coal"));
    CHECK(store_error(data, "coal") == SkinStoreError::Link);
    CHECK_EQ(error_path(data, "coal"), std::string("skins/coal"));
    CHECK(burndot::list_local_skins(data).empty());
    remove_link(data / "skins" / "coal");
    CHECK(fs::exists(outside / "coal" / "skin.json"));

    // skins itself is a link.
    fs::remove_all(data / "skins");
    CHECK(make_directory_link(data / "skins", outside / "skins"));
    CHECK(store_error(data, "coal") == SkinStoreError::Link);
    CHECK_EQ(error_path(data, "coal"), std::string("skins"));
    CHECK(burndot::list_local_skins(data).empty());
    remove_link(data / "skins");
    CHECK(fs::exists(outside / "skins" / "coal" / "skin.json"));

    // skin.json is a link to a file outside.
    fs::create_directories(data / "skins" / "coal");
    if (make_file_link(data / "skins" / "coal" / "skin.json", outside / "coal" / "skin.json")) {
        CHECK(store_error(data, "coal") == SkinStoreError::Link);
        CHECK_EQ(error_path(data, "coal"), std::string("skins/coal/skin.json"));
        remove_link(data / "skins" / "coal" / "skin.json");
    }
    // A link to a folder named skin.json.
    CHECK(make_directory_link(data / "skins" / "coal" / "skin.json", outside / "coal"));
    CHECK(store_error(data, "coal") == SkinStoreError::Link);
    remove_link(data / "skins" / "coal" / "skin.json");

    // The data folder itself may be a link: the user chose it.
    write_file(outside / "real" / "skins" / "coal" / "skin.json", kMinimal);
    const auto linked = outside / "linked-data";
    CHECK(make_directory_link(linked, outside / "real"));
    CHECK(burndot::load_local_skin(linked, "coal").ok());
    CHECK(burndot::list_local_skins(linked) == std::vector<std::string>{"coal"});
    remove_link(linked);

    fs::remove_all(data);
    fs::remove_all(outside);
}

TEST(skin_store_refuses_a_hard_linked_file) {
    const auto data = scratch("hardlink");
    write_file(data / "elsewhere.json", kMinimal);
    fs::create_directories(data / "skins" / "coal");
    std::error_code error;
    fs::create_hard_link(data / "elsewhere.json", data / "skins" / "coal" / "skin.json", error);
    CHECK(!error);
    CHECK(store_error(data, "coal") == SkinStoreError::HardLinked);
    CHECK_EQ(error_path(data, "coal"), std::string("skins/coal/skin.json"));
    // With the other name gone the file has one link again and loads.
    fs::remove(data / "elsewhere.json");
    CHECK(burndot::load_local_skin(data, "coal").ok());
    fs::remove_all(data);
}

TEST(skin_store_checks_the_id_before_any_path) {
    const auto data = scratch("ids");
    write_file(data / "skins" / "Coal" / "skin.json", kMinimal);
    write_file(data / "skin.json", kMinimal);
    write_file(data / "skins" / "skin.json", kMinimal);
    for (const char* id :
         {"",    "Coal", "COAL",  ".",     "..",         "../skins", "a/b",    "a\\b",
          "c:",  "C:",   "coal.", "coal ", " coal",      "co al",    "con",    "prn",
          "aux", "nul",  "com1",  "lpt9",  "local:coal", "\xC3\xA9", "coal\n", "abcdefghijklmnopqrstuvwxyz0123456"}) {
        CHECK(store_error(data, id) == SkinStoreError::BadId);
        CHECK_EQ(error_path(data, id), std::string());
    }
    CHECK(!burndot::valid_local_skin_id(std::string_view("coal\0x", 6)));
    CHECK(burndot::valid_local_skin_id("abcdefghijklmnopqrstuvwxyz012345"));
    for (const char* id : {"a", "-", "_", "com", "com10", "lpt", "nul1", "coal-2", "pixel", "bite"})
        CHECK(burndot::valid_local_skin_id(id));
    fs::remove_all(data);
}

TEST(skin_store_lists_valid_folders_only) {
    const auto data = scratch("list");
    for (const char* name : {"coal", "ash", "pixel", "bite", "a-b_9"})
        write_file(data / "skins" / name / "skin.json", kMinimal);
    // Skipped: names that are not ids, an empty folder is still listed (loading tells what is wrong).
    for (const char* name : {"Coal", "my skin", "a.b", "..x", "con", "abcdefghijklmnopqrstuvwxyz0123456"})
        fs::create_directories(data / "skins" / name);
    fs::create_directories(data / "skins" / "empty");
    write_file(data / "skins" / "loose.json", kMinimal);
    write_file(data / "skins" / "plain", kMinimal);
    fs::create_directories(data / "skins" / fs::path(u8"été"));
    const std::vector<std::string> expected{"a-b_9", "ash", "bite", "coal", "empty", "pixel"};
    CHECK(burndot::list_local_skins(data) == expected);
    // A local folder named like a built-in skin is only ever addressed as local:<id>.
    CHECK(burndot::load_local_skin(data, "pixel").ok());
    CHECK_EQ(burndot::normalize_skin_setting("local:pixel"), std::string("local:pixel"));
    fs::remove_all(data);
}

TEST(skin_store_stops_after_128_entries) {
    const auto data = scratch("many");
    for (int i = 0; i < 200; ++i) {
        char name[8];
        std::snprintf(name, sizeof(name), "s%03d", i);
        fs::create_directories(data / "skins" / name);
    }
    const auto ids = burndot::list_local_skins(data);
    CHECK_EQ(ids.size(), burndot::kLocalSkinMaxEntries);
    CHECK(std::is_sorted(ids.begin(), ids.end()));
    // Files count as entries too: with 128 files first in no particular order, fewer folders may show.
    const auto mixed = scratch("many-mixed");
    for (int i = 0; i < 300; ++i) {
        char name[16];
        std::snprintf(name, sizeof(name), "f%03d.txt", i);
        write_file(mixed / "skins" / name, "x");
    }
    fs::create_directories(mixed / "skins" / "coal");
    CHECK(burndot::list_local_skins(mixed).size() <= 1u);
    // A folder beyond the first 128 entries still loads when asked for by id.
    write_file(mixed / "skins" / "coal" / "skin.json", kMinimal);
    CHECK(burndot::load_local_skin(mixed, "coal").ok());
    fs::remove_all(data);
    fs::remove_all(mixed);
}

TEST(skin_store_passes_parse_errors_through) {
    const auto data = scratch("parse");
    write_file(data / "skins" / "coal" / "skin.json", R"({"skinFormat":1,"dark":{"inkMuted":"#505050"}})");
    const auto result = burndot::load_local_skin(data, "coal");
    CHECK(!result.ok());
    CHECK(result.error.store == SkinStoreError::Parse);
    CHECK(result.error.parse.code == burndot::SkinErrorCode::LowContrast);
    CHECK_EQ(result.error.parse.field, std::string("dark.inkMuted"));
    CHECK_EQ(result.error.parse.other_field, std::string("dark.surface"));
    const std::string text = burndot::skin_load_error_text("en", "coal", result.error);
    CHECK(text.rfind("Skin \"coal\" was not loaded: dark.inkMuted on dark.surface has contrast ", 0) == 0);
    CHECK(text.ends_with(", needs 4.5"));
    write_file(data / "skins" / "coal" / "skin.json", "");
    CHECK(burndot::load_local_skin(data, "coal").error.parse.code == burndot::SkinErrorCode::Syntax);
    fs::remove_all(data);
}

TEST(skin_error_text_in_both_languages) {
    burndot::SkinLoadError error;
    error.store = SkinStoreError::Parse;
    error.path = "skins/coal/skin.json";
    error.parse.code = burndot::SkinErrorCode::LowContrast;
    error.parse.field = "dark.inkMuted";
    error.parse.other_field = "dark.surface";
    error.parse.required = 4.5;
    error.parse.measured = 3.14159;
    CHECK_EQ(burndot::skin_load_error_text("en", "coal", error),
             std::string("Skin \"coal\" was not loaded: dark.inkMuted on dark.surface has contrast 3.14, needs 4.5"));
    CHECK_EQ(burndot::skin_load_error_text("zh", "coal", error),
             std::string("皮肤“coal”未加载：dark.inkMuted 在 dark.surface 上的对比度为 3.14，至少需要 4.5"));
    // Cut, not rounded: just under the bound never reads as the bound.
    error.parse.measured = 4.4999;
    error.parse.required = 3.0;
    CHECK(burndot::skin_load_error_text("en", "coal", error).find("contrast 4.49, needs 3") != std::string::npos);

    error.parse.code = burndot::SkinErrorCode::OutOfRange;
    error.parse.field = "metrics.cardRadius";
    error.parse.min = 0;
    error.parse.max = 16;
    CHECK_EQ(burndot::skin_load_error_text("en", "coal", error),
             std::string("Skin \"coal\" was not loaded: metrics.cardRadius must be from 0 to 16"));

    burndot::SkinLoadError link;
    link.store = SkinStoreError::Link;
    link.path = "skins/coal";
    CHECK_EQ(
        burndot::skin_load_error_text("en", "coal", link),
        std::string("Skin \"coal\" was not loaded: skins/coal is a link or junction, which BurnDot does not follow"));

    // A field from the file cannot inject placeholders.
    error.parse.code = burndot::SkinErrorCode::DuplicateKey;
    error.parse.field = "{id}{path}";
    CHECK(burndot::skin_load_error_text("en", "coal", error).find("{id}{path} appears twice") != std::string::npos);

    // Every store error and every parser code has a message in both languages, with every placeholder filled.
    const auto complete = [](const burndot::SkinLoadError& e) {
        for (const char* language : {"en", "zh"}) {
            const auto text = burndot::skin_load_error_text(language, "coal", e);
            CHECK(text.find('{') == std::string::npos);
            CHECK(text.find("skinErr") == std::string::npos);
            CHECK(text.find("coal") != std::string::npos);
        }
    };
    for (int code = static_cast<int>(SkinStoreError::NoDataFolder); code < static_cast<int>(SkinStoreError::Parse);
         ++code) {
        burndot::SkinLoadError e;
        e.store = static_cast<SkinStoreError>(code);
        e.path = "skins/coal/skin.json";
        complete(e);
    }
    for (int code = 0; code <= static_cast<int>(burndot::SkinErrorCode::LowContrast); ++code) {
        for (const char* field : {"", "dark.ink"}) {
            burndot::SkinLoadError e;
            e.store = SkinStoreError::Parse;
            e.path = "skins/coal/skin.json";
            e.parse.code = static_cast<burndot::SkinErrorCode>(code);
            e.parse.field = field;
            e.parse.other_field = "dark.surface";
            complete(e);
        }
    }
}

TEST(skin_setting_accepts_local_skins) {
    const auto root = scratch("setting");
    std::string error;
    for (const char* stored : {"bite", "pixel", "local:coal", "local:bite", "local:pixel", "local:a-b_9"}) {
        burndot::Settings settings;
        settings.skin = stored;
        CHECK(burndot::save_settings(root, settings, error));
        CHECK_EQ(burndot::load_settings(root).skin, std::string(stored));
    }
    for (const char* odd : {"local:", "local:Coal", "LOCAL:coal", "local:../coal", "local:con", "local:coal ",
                            "local:local:coal", "Local:coal", "coal", "local:abcdefghijklmnopqrstuvwxyz0123456"}) {
        burndot::Settings settings;
        settings.skin = odd;
        CHECK(burndot::save_settings(root, settings, error));
        CHECK_EQ(burndot::load_settings(root).skin, std::string("bite"));
        write_file(root / "settings.json", std::string("{\"skin\":\"") + odd + "\"}");
        CHECK_EQ(burndot::load_settings(root).skin, std::string("bite"));
    }
    fs::remove_all(root);
}

}  // namespace
