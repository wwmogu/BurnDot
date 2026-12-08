# AGENTS.md

Guidance for AI coding agents working on BurnDot. English only.

BurnDot reads the usage logs that coding agents already write on the user's computer and reports token
counts and an **estimated** cost. `burndot.exe` is the Windows floating ball and card (Win32, Direct2D);
`burndot-cli.exe` (`burndot` on Linux) prints text or JSON. C++20 and CMake; vendored yyjson, zstd and SQLite.

**Helping someone install or use it?** Follow "Install (Windows)" in the README
(<https://github.com/wwmogu/BurnDot#install-windows>). Never upload, paste or summarize their real logs;
for a bug report, Report a problem in the window gives a scrubbed text.

## Map

| Directory | Contents |
| --- | --- |
| `include/burndot/` | Public headers, one per module; `burndot.hpp` includes them all. No Win32 types. |
| `src/` | Core: one parser per source, pricing, reports, time, strings. OS and network files: see `scripts/check_layers.py`. |
| `cli/` | Command-line entry points. |
| `ui/` | Windows window layer. Not built on Linux; colours come from the skin. |
| `tests/` | Unit tests on synthetic logs, golden CLI output, check-script tests. |
| `scripts/` | Checks, data rebuilds, packaging. |
| `data/`, `third_party/` | Embedded tables and vendored code. Never edit by hand. |

## Build and test

```sh
cmake -S . -B build -G Ninja            # add -DBURNDOT_WITH_NET=OFF without libcurl
cmake --build build
ctest --test-dir build --output-on-failure
```

`ctest` runs the unit tests and every check named below. Other builds (Windows, sanitizers, golden
updates, card screenshots): [CONTRIBUTING.md](CONTRIBUTING.md#build-and-test).

**As a subproject.** Another CMake project may add this directory (`add_subdirectory`, or FetchContent at a
tag) and link `burndot_core`, `burndot_platform` and, with `BURNDOT_WITH_NET=ON`, `burndot_net`. The tests are
off there (`BURNDOT_BUILD_TESTS`). So name BurnDot's own files with `CMAKE_CURRENT_SOURCE_DIR`, never
`CMAKE_SOURCE_DIR`, which is the parent's. The C++ headers are not a stable interface before 1.0: they may
change in any release, and a user pins a tag. The stable interface is the JSON output (promise 6).

## Product promises

A change that breaks one is rejected. A check only reports after the fact.

1. No telemetry, no background network: only `src/price_update.cpp`, on a user action, one HTTPS GET.
   Checked by `scripts/check_privacy.py` and `tests/test_privacy.cpp`. The one exception the user opts into:
   with "Antigravity weekly quota", "Codex live weekly limit" or "Claude live weekly limit" on, the window runs
   the official `agy`, `codex app-server` or the user's own `claude` (`ui/agy_probe.cpp`, `ui/codex_probe.cpp`,
   `ui/claude_probe.cpp`), which go online with their own login; BurnDot never reads their tokens or files and
   never sends `claude` a prompt. `scripts/check_privacy.py` fails on any other program start (`LAUNCH_ALLOWED`).
2. Nothing is written until the user picks a data folder, and then only there (plus `burndot-home.txt`
   beside the program). Checked by the unit tests.
3. Logs are read-only: no symlinks or reparse points, no credential-like files (`blocked_name` in
   `src/files.cpp`), never Codex `config.toml`. Checked by the unit tests.
4. Costs are estimates; an unknown model is flagged by name, never guessed or free. Checked by the unit
   tests.
5. No real data in the repository: fixtures use `alice`, `acme`, `/home/alice`. Checked by
   `scripts/check_personal_data.py` (pre-commit hook and `privacy-gate`).
6. The JSON output is a contract (`schemaVersion` 1): renaming or removing a field needs a version bump.
   Checked by the `cli_golden` test.

## Rules no check can hold

- Stay inside the issue even when a nearby fix looks free; propose the new issue to the person instead.
- Never claim a Windows check from a Linux build.
- In the pull request, explain where the change sits and why not the obvious alternative.
- Never skip or weaken a test or check to make a change pass.
- Do not add speed or accuracy claims to the README that were not measured.
- If a parser change alters the records of an unchanged file, bump `kParserVersion` in `src/load.cpp`.
- Convert paths to and from UTF-8 explicitly (`path::string()` is not UTF-8 on Windows). Add token
  counts (`int64`) with `checked_add`.

## Recipes

**Add a log source.** A `Source` value and a `kSources` row (`src/names.cpp`); parser and dedup in
`src/<name>.cpp`, discover in `src/files.cpp`, declared in `include/burndot/parse.hpp` and `discover.hpp`;
a label in `src/i18n.cpp`, synthetic tests, a row in both README source tables. Never move existing
`settings.json` bit positions. A source kept in SQLite sets `SourceSpec::sqlite` (table, columns, row parser)
instead of `parse`, or `SqliteTable::read` for its own queries (joins, JSON fields; see `src/opencode.cpp`); `src/files.cpp` reads it through the read-only `SqliteReader`.

**Add a setting.** The `Settings` field, read and written in `src/paths.cpp`; the control in
`ui/settings_pages.cpp`, applied in `SettingsWindow::change` (`ui/settings_window.cpp`); strings in
`src/i18n.cpp` and `settings_string_ids()`.

## Workflow

Follow [CONTRIBUTING.md](CONTRIBUTING.md#contribution-workflow): one issue, branch and pull request; the
template; the AI trailer. For one step of a larger issue, rule 5 there (sub-issues) applies before you start.
