#!/usr/bin/env python3
"""Fail if BurnDot sources grow a telemetry or silent-network path, or if the
repository is about to contain personal data or secrets.

The first part is a text scan of the program we ship: no telemetry words, no
network API outside the price update, and no other program started outside the
opt-in quota probes (#239). It does not prove the absence of every possible
side effect; the unit tests cover the runtime rules
(no cache without a chosen folder, credential-like names are not opened, price
updates reject an empty folder and plain http). The second part is
scripts/check_personal_data.py; see that file for its rules.
"""

import pathlib
import re
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import check_layers  # noqa: E402
import check_personal_data  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[1]
BANNED = (
    "sentry",
    "telemetry",
    "google-analytics",
    "mixpanel",
    "amplitude",
    "phone-home",
    "appdata",
    "xdg_config_home",
    ".config/burndot",
    "api_key",
)
NETWORK = ("curl_easy", "winhttp", "internetopen", "getaddrinfo")
EXTENSIONS = {".cpp", ".hpp", ".h", ".rc", ".manifest"}
SKIP = ("third_party/", "build", "tests/")


# The one shipped file that may name Windows' roaming and local application data folders, read-only, for
# sources' default folders (owner decisions, #304 and #312). Only their environment variables' names, quoted,
# once each.
ROAMING_FILE = "src/roaming.cpp"
ROAMING_LITERALS = ('"appdata"', '"localappdata"')

# Starting another program (#239). AGENTS.md promise 1 allows one kind: the opt-in quota probes run an
# agent's own tool through ui/hidden_process.cpp, the only CreateProcessW. Besides them, two buttons open a
# folder or a link with ShellExecuteW on a user action. Every other use of these APIs fails, and so does a
# use beyond the count below, so a new caller needs a reviewed change to this table.
LAUNCH = re.compile(
    r"\b(?P<name>CreateProcess\w*|WinExec|ShellExecute\w*|posix_spawnp?|_?w?popen|run_hidden)\b"
    r"|\b(?P<call>_?w?system|_?w?spawn[lv]p?e?|_?w?exec[lv]p?e?|v?fork)\s*\("
)
LAUNCH_ALLOWED = {
    "ui/hidden_process.hpp": {"run_hidden": 1},
    "ui/hidden_process.cpp": {"run_hidden": 1, "CreateProcessW": 1},
    "ui/agy_probe.cpp": {"run_hidden": 2},
    "ui/codex_probe.cpp": {"run_hidden": 1},
    "ui/claude_probe.cpp": {"run_hidden": 1},
    "ui/settings_window.cpp": {"ShellExecuteW": 1},  # Open the data folder
    "ui/app_dialogs.cpp": {"ShellExecuteW": 1},  # Report a problem opens the issue page
}

HOOK = ".githooks/pre-commit"


def hook_mode_problem(ls_files_output):
    """Why the pre-commit hook as git records it would not run (#25), or None. Takes `git ls-files -s HOOK`."""
    fields = (ls_files_output or "").split()
    if not fields:
        return f"{HOOK} is not in the git index"
    if fields[0] != "100755":
        return f"{HOOK} has mode {fields[0]} in the git index, not 100755: run git update-index --chmod=+x {HOOK}"
    return None


def banned_words(relative, text):
    """Problems for the banned words in one shipped file. text is the file's lowercased contents."""
    problems = []
    for word in BANNED:
        count = text.count(word)
        if word == "appdata" and relative == ROAMING_FILE:
            count -= sum(1 for literal in ROAMING_LITERALS if text.count(literal) == 1)
        if count > 0:
            problems.append(f"{relative} contains {word}")
    return problems


def without_comments(text):
    """text with its comments (and raw strings) blanked, so a comment may name an API."""
    return check_layers.COMMENTS_OR_LITERALS.sub(
        lambda match: re.sub(r"[^\n]", " ", match[0]) if match["skip"] else match[0], text
    )


def process_launches(relative, text):
    """Problems for the program-starting APIs in one shipped file. text is the file's contents as written."""
    counts = {}
    for match in LAUNCH.finditer(without_comments(text)):
        name = match["name"] or match["call"]
        counts[name] = counts.get(name, 0) + 1
    allowed = LAUNCH_ALLOWED.get(relative, {})
    return [
        f"{relative} starts a program with {name} ({count}x, allowed {allowed.get(name, 0)}): only the opt-in "
        "quota probes may (AGENTS.md promise 1); see LAUNCH_ALLOWED in scripts/check_privacy.py"
        for name, count in sorted(counts.items())
        if count > allowed.get(name, 0)
    ]


def main() -> int:
    failures = []
    scanned = 0
    for path in ROOT.rglob("*"):
        if not path.is_file() or path.suffix not in EXTENSIONS:
            continue
        relative = path.relative_to(ROOT).as_posix()
        if relative.startswith(SKIP):
            continue
        original = path.read_text(encoding="utf-8", errors="replace")
        text = original.lower()
        scanned += 1
        failures += banned_words(relative, text)
        failures += process_launches(relative, original)
        if relative != "src/price_update.cpp":
            for word in NETWORK:
                if word in text:
                    failures.append(f"{relative} contains network API {word}")
    if scanned < 10:
        failures.append(f"only scanned {scanned} files")
    # The mode git stores, not the file system's, so this works on Windows too. Skipped outside a clone.
    if check_personal_data.in_git_work_tree():
        problem = hook_mode_problem(check_personal_data.git("ls-files", "-s", "--", HOOK))
        if problem:
            failures.append(problem)
    personal, checked = check_personal_data.scan()
    failures += personal
    if failures:
        print("\n".join(failures))
        return 1
    print(f"privacy scan ok ({scanned} source files, {checked} files checked for personal data)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
