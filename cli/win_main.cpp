// Console-subsystem entry. The CRT connects stdout and stderr before main,
// including when cmd or PowerShell redirects them. This file does not open a window.

#include "cli.hpp"

#include <cwchar>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

namespace {

// Converts without the terminator so the output buffer is exactly the reported size.
std::string narrow(const wchar_t* text) {
    if (!text || !*text) return {};
    const int length = static_cast<int>(std::wcslen(text));
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, length, out.data(), size, nullptr, nullptr);
    return out;
}

}  // namespace

int main() {
    // Same DLL search rule as burndot.exe: System32 only, never the program folder.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    int argc = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!wide || argc < 1) {
        char* argv[] = {const_cast<char*>("burndot-cli")};
        return burndot_main(1, argv);
    }
    std::vector<std::string> owned(static_cast<std::size_t>(argc));
    std::vector<char*> argv(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        owned[static_cast<std::size_t>(i)] = narrow(wide[i]);
        argv[static_cast<std::size_t>(i)] = owned[static_cast<std::size_t>(i)].data();
    }
    LocalFree(wide);
    return burndot_main(argc, argv.data());
}
