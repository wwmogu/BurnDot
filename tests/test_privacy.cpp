#include "test_runner.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace {

std::string lower_copy(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

}  // namespace

TEST(sources_have_no_telemetry_and_network_is_isolated) {
    const std::filesystem::path root = BURNDOT_SOURCE_DIR;
    const char* banned[] = {"sentry",     "telemetry", "google-analytics", "mixpanel",        "amplitude",
                            "phone-home", "appdata",   "xdg_config_home",  ".config/burndot", "api_key"};
    const char* network[] = {"curl_easy", "winhttp", "internetopen", "getaddrinfo"};
    int files = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
        if (!entry.is_regular_file()) continue;
        const auto path = entry.path();
        const auto relative = std::filesystem::relative(path, root).generic_string();
        if (relative.rfind("third_party/", 0) == 0 || relative.rfind("build", 0) == 0 ||
            relative.rfind("tests/", 0) == 0) {
            continue;
        }
        const auto ext = path.extension().string();
        if (ext != ".cpp" && ext != ".hpp" && ext != ".h" && ext != ".rc") continue;
        std::ifstream input(path);
        std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        const std::string lowered = lower_copy(text);
        ++files;
        for (const char* word : banned) {
            std::string scanned = lowered;
            // src/roaming.cpp may name each app data folder's variable once, quoted (#304, #312), as in
            // check_privacy.py.
            if (relative == "src/roaming.cpp" && std::string_view(word) == "appdata") {
                for (const std::string literal : {"\"appdata\"", "\"localappdata\""}) {
                    const auto at = scanned.find(literal);
                    if (at != std::string::npos && scanned.find(literal, at + 1) == std::string::npos)
                        scanned.erase(at, literal.size());
                }
            }
            if (scanned.find(word) != std::string::npos) throw test::Fail(relative + " contains " + word);
        }
        if (relative != "src/price_update.cpp") {
            for (const char* word : network) {
                if (lowered.find(word) != std::string::npos) {
                    throw test::Fail(relative + " contains network API " + word);
                }
            }
        }
    }
    CHECK(files > 10);
}
