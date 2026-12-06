// Windows' roaming and local application data folders. This is the only shipped file that names their
// environment variables: scripts/check_privacy.py allows each of those two literals here, once, and nowhere
// else (#304, #312). Discovery uses the folders only for the few usage files some sources keep under them,
// opens those files read-only, and only for sources the user turned on.
#include "burndot/discover.hpp"
#include "burndot/paths.hpp"

namespace burndot {
namespace {

// Blank or relative values are ignored: a relative one would resolve against the working directory.
std::filesystem::path absolute_folder(const std::string& value) {
    if (value.find_first_not_of(" \t\r\n") == std::string::npos) return {};
    std::filesystem::path folder = path_from_utf8(value);
    if (!folder.is_absolute()) return {};
    return folder;
}

}  // namespace

std::filesystem::path roaming_folder(const std::function<std::string(const char*)>& get) {
    return absolute_folder(get("APPDATA"));
}

std::filesystem::path local_app_data_folder(const std::function<std::string(const char*)>& get) {
    return absolute_folder(get("LOCALAPPDATA"));
}

}  // namespace burndot
