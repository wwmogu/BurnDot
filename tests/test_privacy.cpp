#include "test_runner.hpp"

#include "cli_path.h"
#include "burndot/burndot.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/wait.h>

namespace {

std::string lower_copy(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

bool contains(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

struct Command {
    int code = -1;
    std::string out;
};

Command run_command(const std::string& args, bool keep_stderr) {
    const std::string command =
        std::string("\"") + BURNDOT_CLI + "\" " + args + (keep_stderr ? " 2>&1" : " 2>/dev/null");
    FILE* pipe = popen(command.c_str(), "r");
    CHECK(pipe);
    Command result;
    char buffer[1024];
    while (std::fgets(buffer, sizeof(buffer), pipe)) result.out += buffer;
    const int status = pclose(pipe);
    CHECK(WIFEXITED(status));
    result.code = WEXITSTATUS(status);
    return result;
}

Command run(const std::string& args) { return run_command(args, false); }

}  // namespace

TEST(sources_have_no_telemetry_and_network_is_isolated) {
    const std::filesystem::path root = BURNDOT_SOURCE_DIR;
    const char* banned[] = {"sentry",     "telemetry", "google-analytics", "mixpanel",           "amplitude",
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
            CHECK(lowered.find(word) == std::string::npos);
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

TEST(cli_json_is_stable_and_offline) {
    auto root = std::filesystem::temp_directory_path() / "burndot-cli";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "projects" / "demo");
    {
        std::ofstream output(root / "projects" / "demo" / "a.jsonl");
        output << "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:00Z\","
                  "\"message\":{\"id\":\"m\",\"model\":\"claude-sonnet-4-20250514\",\"usage\":{"
                  "\"input_tokens\":1000000,\"output_tokens\":0},\"costUSD\":9.5}}\n";
    }
    auto json = run("--json --no-cache --timezone UTC --mode auto --claude \"" + root.string() + "\"");
    CHECK_EQ(json.code, 0);
    CHECK(contains(json.out, "\"schemaVersion\":1"));
    CHECK(contains(json.out, "\"totalCost\":9.5"));
    CHECK(contains(json.out, "\"costIsEstimate\":true"));
    CHECK(!std::filesystem::exists(root / "usage-cache.json"));
    CHECK(!std::filesystem::exists(root / "burndot-data"));

    auto bad = run("--timezone Not/AZone --claude \"" + root.string() + "\"");
    CHECK_EQ(bad.code, 2);
    auto help = run("--help");
    CHECK_EQ(help.code, 0);
    CHECK(contains(help.out, "BurnDot"));
    CHECK(contains(help.out, "--diagnose"));
    CHECK(contains(help.out, "burndot-cli.exe"));

    auto missing = root / "does-not-exist";
    auto data = root / "should-not-be-created";
    auto diag = run("--diagnose --language en --claude \"" + missing.string() + "\" --codex \"" + missing.string() +
                    "\" --grok \"" + missing.string() + "\" --data-dir \"" + data.string() + "\"");
    CHECK_EQ(diag.code, 0);
    CHECK(contains(diag.out, "exists") || contains(diag.out, "(missing)"));
    CHECK(diag.out.find(missing.string()) != std::string::npos);
    CHECK(contains(diag.out, "Writes"));
    CHECK(contains(diag.out, "none"));
    CHECK(contains(diag.out, "parse"));
    CHECK(!std::filesystem::exists(data));
    CHECK(!std::filesystem::exists(root / "usage-cache.json"));

    auto progress = run_command("--diagnose --language en --claude \"" + missing.string() + "\" --codex \"" +
                                    missing.string() + "\" --grok \"" + missing.string() + "\" --pi \"" +
                                    missing.string() + "\" --dsh \"" + missing.string() + "\"",
                                true);
    CHECK_EQ(progress.code, 0);
    CHECK(contains(progress.out, "Scanning logs"));
    CHECK(contains(progress.out, "No data folder"));
    CHECK(contains(progress.out, "does not write"));
    CHECK(contains(progress.out, "not opened"));
    CHECK(!std::filesystem::exists(data));
    std::filesystem::remove_all(root);
}
