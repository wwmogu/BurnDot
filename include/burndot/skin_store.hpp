#pragma once

// Local skins: <data folder>/skins/<id>/skin.json. Finds and reads them; never writes, never creates
// the skins folder, never touches anything outside the data folder. docs/skins.md describes the format.
//
// Opening is done one path component at a time from the data folder: "skins", then "<id>", then
// "skin.json". A component that is a symlink, junction or other reparse point is refused, and so is a
// skins or <id> that is not a directory, a skin.json that is not a regular file, and a skin.json with
// more than one hard link. The file is read from the handle that was checked, at most
// kSkinFileMaxBytes + 1 bytes (the extra byte detects an oversized file), and given to parse_skin_json.
// The data folder itself may be a link: the user chose it.

#include "burndot/skin.hpp"
#include "burndot/skin_file.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

// Directory entries list_local_skins() looks at, whatever they are. The rest of a larger folder is
// not read.
inline constexpr std::size_t kLocalSkinMaxEntries = 128;

// Why a local skin was not loaded, before its text reached the parser.
enum class SkinStoreError : std::uint8_t {
    None,
    NoDataFolder,       // no data folder is selected
    BadId,              // the id is not valid_local_skin_id()
    NotFound,           // path does not exist
    NotADirectory,      // path (skins or skins/<id>) is not a directory
    NotARegularFile,    // path (skin.json) is a directory, device, pipe or socket
    Link,               // path is a symlink, junction or other reparse point
    HardLinked,         // skin.json has more than one hard link
    TooLarge,           // skin.json is larger than kSkinFileMaxBytes
    ReadFailed,         // path could not be opened or read (permissions, sharing, I/O)
    OutsideDataFolder,  // Windows: the opened object is not where its path says (moved while opening)
    Parse,              // the text was read; parse holds the parser's error
};

struct SkinLoadError {
    SkinStoreError store = SkinStoreError::None;
    // The path at fault, relative to the data folder with '/' separators: "skins", "skins/coal" or
    // "skins/coal/skin.json". Empty for NoDataFolder and BadId.
    std::string path;
    SkinParseError parse;  // meaningful only for Parse
};

struct SkinLoadResult {
    std::optional<SkinFile> skin;
    SkinLoadError error;  // meaningful only when skin is empty
    bool ok() const { return skin.has_value(); }
};

// The ids of the folders directly in <data_dir>/skins that are directories (not links) with a valid
// id, sorted. Looks at no more than kLocalSkinMaxEntries entries, in the order the file system gives
// them. Empty when data_dir is empty, or skins is missing, not a directory, or a link. Reads no file.
std::vector<std::string> list_local_skins(const std::filesystem::path& data_dir);

// Reads and parses <data_dir>/skins/<id>/skin.json. The id is checked before any path is built.
SkinLoadResult load_local_skin(const std::filesystem::path& data_dir, std::string_view id);

// The line the Settings window shows, in "en" or "zh", naming the skin, the reason and the path or
// field: Skin "coal" was not loaded: dark.inkMuted on dark.surface has contrast 3.1, needs 4.5.
// A measured contrast is cut (not rounded) to two decimals, so it never reads as the required ratio.
std::string skin_load_error_text(std::string_view language, std::string_view id, const SkinLoadError& error);

}  // namespace burndot
