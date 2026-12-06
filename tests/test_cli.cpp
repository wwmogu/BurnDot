#include "test_runner.hpp"

#include "cli_path.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/wait.h>

namespace {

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

    // --statusline saves Claude's weekly limit in the data folder and prints one line (#233).
    {
        std::filesystem::create_directories(root / "status-data");
        std::ofstream(root / "status.json")
            << "{\"session_id\":\"s\",\"rate_limits\":{\"seven_day\":{\"used_percentage\":41.2,"
               "\"resets_at\":4102444800}}}";
        auto status = run("--statusline --language en --data-dir \"" + (root / "status-data").string() + "\" < \"" +
                          (root / "status.json").string() + "\"");
        CHECK_EQ(status.code, 0);
        CHECK(contains(status.out, "Claude weekly limit 41% used"));
        CHECK(std::filesystem::is_regular_file(root / "status-data" / "account-limits.json"));
        auto quiet = run("--statusline --quiet --data-dir \"" + (root / "status-data").string() + "\" < \"" +
                         (root / "status.json").string() + "\"");
        CHECK_EQ(quiet.code, 0);
        CHECK(quiet.out.empty());
        auto report = run("--json --no-cache --claude \"" + root.string() + "\" --data-dir \"" +
                          (root / "status-data").string() + "\"");
        CHECK(contains(report.out, "\"claudeWeeklyLimit\":{\"usedPercent\":41.2"));
        // Without rate_limits nothing is printed or saved, and the exit code is still 0.
        std::ofstream(root / "plain.json") << "{\"session_id\":\"s\"}";
        auto plain = run("--statusline --data-dir \"" + (root / "plain-data").string() + "\" < \"" +
                         (root / "plain.json").string() + "\"");
        CHECK_EQ(plain.code, 0);
        CHECK(plain.out.empty());
        CHECK(!std::filesystem::exists(root / "plain-data"));
    }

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
