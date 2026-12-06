// Windows' roaming application data folder. This is the only shipped file that names its environment
// variable: scripts/check_privacy.py allows that one literal here and nowhere else (#304). Discovery uses the
// folder only for the few usage files Cline and Goose keep under it, opens them read-only, and only for
// sources the user turned on.
#include "burndot/discover.hpp"
#include "burndot/paths.hpp"

namespace burndot {

std::filesystem::path roaming_folder(const std::function<std::string(const char*)>& get) {
    const std::string value = get("APPDATA");
    if (value.find_first_not_of(" \t\r\n") == std::string::npos) return {};
    std::filesystem::path folder = path_from_utf8(value);
    // A relative value would resolve against the working directory, so it is ignored.
    if (!folder.is_absolute()) return {};
    return folder;
}

}  // namespace burndot
