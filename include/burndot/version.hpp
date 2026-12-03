#pragma once

// Program version, schema version, and the fixed texts and links the programs share.

namespace burndot {

inline constexpr int kSchemaVersion = 1;
inline constexpr const char* kVersion = "0.5.1";
// Opened in the browser only after the user reviews a report. The program does not post it.
// No GitHub repository was named for this project, so this is the single place to change.
inline constexpr const char* kReportIssueUrl = "https://github.com/wwmogu/BurnDot/issues/new";
inline constexpr int kGithubUrlLimit = 7500;

// burndot.exe is the Windows GUI program and only opens the ball.
// Any extra argument is a command. That executable does not run commands.
inline bool gui_exe_has_cli_args(int argc) { return argc > 1; }

// One line, CRLF, no dialog. The console program is burndot-cli.exe.
inline constexpr const char* kGuiCliHint =
    "burndot.exe is the floating window. Run burndot-cli.exe for --help, --version, --diagnose, and other "
    "commands.\r\n";

}  // namespace burndot
