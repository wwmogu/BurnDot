#pragma once
// Runs an agent's own command line tool with no window, for the account quota (#232). The program and
// anything it starts run in a job object that ends with the call, so nothing is left behind.

#include <atomic>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace ui {

struct HiddenRun {
    bool started = false;
    bool finished = false;  // the program exited, or `done` said its output was complete
    std::string out;        // stdout, at most 512 KiB
    std::string err;        // stderr, at most 512 KiB
};

struct HiddenRunOptions {
    std::wstring program;  // full path of an .exe, or of a .cmd run through cmd.exe
    std::wstring arguments;
    std::string input;  // written to stdin at the start
    // false: stdin is closed right after `input`, so a tool that reads stdin sees its end. true: it stays
    // open until the run ends (a server such as codex app-server would stop at end of input).
    bool keep_stdin_open = false;
    unsigned timeout_ms = 30000;
    // Extra variables, each NAME=value, set over the current environment.
    std::vector<std::wstring> environment;
    // The working folder; empty keeps BurnDot's own.
    std::wstring directory;
    // Optional: called with stdout so far; true ends the run as complete.
    std::function<bool(std::string_view)> done;
    // Optional: true ends the run (the app is quitting).
    const std::atomic<bool>* stop = nullptr;
};

HiddenRun run_hidden(const HiddenRunOptions& options);

// The full path of `name` (e.g. L"agy.exe") in a folder on PATH, or empty. Only PATH is searched.
std::wstring find_on_path(const wchar_t* name);

}  // namespace ui
