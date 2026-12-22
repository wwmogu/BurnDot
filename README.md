<img src="assets/burndot.png" alt="BurnDot icon" width="96" align="right">

# BurnDot

**English** | [简体中文](README_CN.md)

BurnDot reads the usage logs that coding agents already write on your own computer and shows how many tokens you used and an **estimated** cost. It runs offline, has no telemetry, and never uploads your usage.

- **Windows:** a small floating ball on the screen edge (`burndot.exe`). Click it for a card with today, this week, and this month, per source. `burndot-cli.exe` prints the same numbers as text or JSON.
- **Linux:** a command-line build (`burndot`) exists mainly for development and the test suite.

<p>
  <img src="assets/screenshot-panel.png" alt="The BurnDot card in the dark theme: this week's estimated cost, a token share bar, tokens and cost per source, and a 14-day chart" width="300">
  <img src="assets/screenshot-panel-light.png" alt="The same card in the light theme" width="300">
  <img src="assets/screenshot-ball-cost.png" alt="The floating ball showing today's estimated cost, with an up arrow for above the usual pace" width="72">
  <img src="assets/screenshot-ball-tokens.png" alt="The floating ball showing today's tokens, with an up arrow for above the usual pace" width="72">
</p>

Supported sources:

| Source | Where it reads (defaults) |
| --- | --- |
| Claude Code | `CLAUDE_CONFIG_DIR`, otherwise `~/.config/claude/projects` and `~/.claude/projects` |
| Codex | `CODEX_HOME`, otherwise `~/.codex` (`sessions/` and `archived_sessions/`; `.jsonl` and `.jsonl.zst`) |
| Grok Build | `GROK_HOME`, otherwise `~/.grok` (`sessions/**/updates.jsonl`) |
| Pi | `PI_CODING_AGENT_SESSION_DIR`, `PI_CODING_AGENT_DIR/sessions`, `PI_AGENT_DIR/sessions`, otherwise `~/.pi/agent/sessions` |
| DeepSeek Harness | `DSH_HOME`, otherwise `~/.dsh` (`sessions/`) |
| Google Antigravity (app, IDE, `agy` CLI) | `ANTIGRAVITY_DATA_DIR` (comma-separated), otherwise `~/.gemini/antigravity`, `antigravity-cli`, `antigravity-ide`, `antigravity-insiders` and `antigravity-backup`, plus the stores Orca runs `agy` with (`orca/agy-sessions/*` in the roaming AppData folder, `~/.config` or `~/Library/Application Support`, and `~/.gemini/sessions/*`) (only `brain/*/.system_generated/logs/transcript_full.jsonl`) |
| Gemini CLI (off by default) | `GEMINI_DATA_DIR` (comma-separated), otherwise `~/.gemini/tmp` (only `*/chats/**/*.json` and `*.jsonl`) |
| GitHub Copilot CLI (off by default) | `COPILOT_HOME` (comma-separated), otherwise `~/.copilot` (only `session-state/*/events.jsonl`) |
| Hermes Agent (off by default) | `HERMES_HOME` (comma-separated), otherwise `~/.hermes` (only `state.db`, read-only) |
| Qwen Code (off by default) | `QWEN_RUNTIME_DIR`, then `QWEN_HOME` (comma-separated), otherwise `~/.qwen` (only `projects/*/chats/<session>.jsonl` and `chats/archive/`) |
| Kimi CLI and Kimi Code (off by default) | `KIMI_SHARE_DIR` (comma-separated), otherwise `~/.kimi` and `~/.kimi-code` (only `sessions/*/*/wire.jsonl` and sub-agents' `agents/*/wire.jsonl`) |
| Amp (off by default) | `AMP_DATA_DIR` (comma-separated), otherwise `~/.local/share/amp` (only `threads/T-*.json`) |
| Factory Droid (off by default) | `DROID_SESSIONS_DIR` (comma-separated), otherwise `~/.factory/sessions` (only `*.settings.json`) |
| Codebuff (off by default) | `CODEBUFF_DATA_DIR` (comma-separated), otherwise `~/.config/manicode`, `manicode-dev` and `manicode-staging` (only `projects/*/chats/*/chat-messages.json`) |
| Cline and Roo Code (off by default) | `CLINE_DATA_DIR` (comma-separated), otherwise `~/.cline` and the Cline and Roo Code extension storage of VS Code, VS Code Insiders, Cursor, Windsurf and VSCodium under `~/.config`, and on Windows under `%APPDATA%` (only `tasks/*/ui_messages.json` and Cline CLI `sessions/*/<id>.messages.json`) |
| Goose (off by default) | `GOOSE_PATH_ROOT` (comma-separated; reads `<root>/data`), otherwise `~/.local/share/goose` and `~/.local/share/Block/goose`, and on Windows `%APPDATA%\Block\goose\data` (only `sessions/sessions.db`, read-only) |
| OpenCode (off by default) | `OPENCODE_DATA_DIR` (comma-separated), otherwise `XDG_DATA_HOME/opencode`, otherwise `~/.local/share/opencode` (only `opencode.db` and `opencode-<channel>.db`, read-only) |
| Kilo CLI (off by default) | `KILO_DATA_DIR` (comma-separated), otherwise `XDG_DATA_HOME/kilo`, otherwise `~/.local/share/kilo` (only `kilo.db`, `kilo-<channel>.db` and `opencode-<channel>.db`, read-only) |
| ZCode (off by default) | `ZCODE_HOME` (comma-separated), otherwise `~/.zcode` (only `cli/db/db.sqlite`, read-only) |
| OpenClaw (off by default) | `OPENCLAW_DIR` (comma-separated), otherwise `~/.openclaw`, `~/.clawdbot`, `~/.moltbot` and `~/.moldbot` (only `agents/*/sessions/` and `sessions/` transcripts, and `agents/*/agent/openclaw-agent.sqlite`, read-only) |
| oh-my-pi (off by default) | `PI_CONFIG_DIR` (a folder name under home, instead of `.omp`), otherwise `~/.omp`: `agent/sessions/` and each profile's `profiles/*/agent/sessions/`; also `$XDG_DATA_HOME/omp/sessions/` and its profiles when `XDG_DATA_HOME` is set (only `.jsonl` session transcripts, including subagents') |
| Devin (off by default) | `DEVIN_DATA_DIR` (comma-separated), otherwise `XDG_DATA_HOME/devin` or `~/.local/share/devin`, and on Windows `%APPDATA%\devin` (only `cli/sessions.db`, read-only) |
| Mux (Xum) (off by default) | `XUM_ROOT`, then `MUX_ROOT` (comma-separated), otherwise `~/.xum`, `~/.mux` and `~/.cmux` (only `sessions/*/chat.jsonl`, `chat-archive.jsonl` and `headless-usage.jsonl`, and the same files of archived sub-agents) |
| Zed (off by default) | `ZED_DATA_DIR` (comma-separated), otherwise `XDG_DATA_HOME/zed`, otherwise `~/.local/share/zed`; on Windows also `Zed` in the local app data folder (only `threads/threads.db`, read-only) |
| Forge (off by default) | `FORGE_CONFIG` (comma-separated), otherwise `~/forge` and `~/.forge` (only `.forge.db`, read-only) |
| Mistral Vibe (off by default) | `VIBE_HOME` (comma-separated), otherwise `~/.vibe`: `logs/session/*/meta.json` (Vibe 2) and the latest `logs/session/unified/*/generations/*/checkpoint.json` with its session's `meta.json` (Vibe 3) |
| MiniMax Code (off by default) | `MINIMAX_DATA_DIR`, then `MAVIS_DATA_DIR` (comma-separated), otherwise `~/.minimax` (only `v2/sqlite/runtime-state.sqlite`, read-only) |

Sources marked "off by default" are read by the window only after you turn them on in Settings → Sources; `burndot-cli` reads every source unless you name some with their folder flags.

`~` is `USERPROFILE` on Windows and `HOME` on Linux. Costs are estimates and may differ from your bill. A model with no known price is flagged by name instead of being counted as free.

> BurnDot is an independent project. It is not affiliated with, endorsed by, or sponsored by Anthropic, OpenAI, xAI, DeepSeek, Google, GitHub, Alibaba, Moonshot AI, Amp, Factory, Codebuff, Cline, Roo Code, Block, Kilo Code, Cognition, Coder, Zed Industries, Antinomy, Mistral AI, MiniMax, or the authors of any other tool it reads. Claude, Claude Code, Codex, Grok, Grok Build, Pi, DeepSeek, Antigravity, Gemini, GitHub Copilot, Hermes, Qwen, Kimi, Amp, Droid, Codebuff, Cline, Roo Code, Goose, OpenCode, Kilo, ZCode, OpenClaw, oh-my-pi, Devin, Mux, Zed, Forge, Mistral Vibe, MiniMax Code, and other names are trademarks of their respective owners and are used only to say which logs BurnDot can read.

## Quick start with an AI agent

Tell your coding agent (Claude Code, Codex, Cursor, or any other):

```text
Read https://raw.githubusercontent.com/wwmogu/BurnDot/main/AGENTS.md and help me install and run BurnDot.
```

To work on the code instead, clone the repository and tell the agent: `Read AGENTS.md, then help me with <task>`. [AGENTS.md](AGENTS.md) points to the install steps below and holds the repository map, the build and test commands, and the rules a change must keep (no telemetry, no writes outside the chosen folder, synthetic test data only).

## Install (Windows)

1. Download the release zip and extract it anywhere. It contains `burndot.exe`, `burndot-cli.exe`, this README, the changelog, `LICENSE`, and `THIRD_PARTY_NOTICES.md`.
2. Check the zip (`BurnDot-X.Y.Z-windows-x64.zip`) against the `SHA256SUMS.txt` file from the same release.
3. Run `burndot.exe`.

Notes:

- **The executables are not code-signed.** Windows SmartScreen may warn that the publisher is unknown ("Windows protected your PC"). That is expected for an unsigned program. Verify the SHA256 sum, or build from source.
- **Visual C++ runtime.** The MSVC build links the Microsoft C++ runtime dynamically. If Windows reports a missing `VCRUNTIME140.dll` or `MSVCP140.dll`, install the "Microsoft Visual C++ Redistributable (x64)" for Visual Studio 2015–2022.
- Built for Windows 10 or later (`_WIN32_WINNT=0x0A00`). It has not been tested on Windows 10 specifically.

On first launch BurnDot asks where to keep its cache and price snapshot: choose a folder, choose portable mode (`burndot-data` next to the program), or continue without saving. It writes nothing before you choose.

## Using it

**The ball.** Drag it anywhere; near the left, right, or top edge it docks and tucks half out of sight. Click for the card. Right-click for Refresh, Settings, Reset position, Report a problem, and Quit. A tray icon offers Show/Hide. The ball shows today's estimated cost, today's tokens, or this week's estimated cost; Settings → "Ball shows" picks which. On the two today faces, a small arrow after the caption compares today so far with your own recent days by the same time of day: up for above usual, a level bar for near, down for below. It appears only once there are at least 5 days with usage in the last 14, and not for a cost that includes a model without a price.

**The card.** Tabs for Today, This week, and This month (More: Yesterday, Last 7 days, Last 30 days, This year, All, or a custom range). A "Token share" bar above the source rows and a percent on each row show each source's share of the tokens. Click a source to expand input, output, and cache counts, the top models, and whether its cost was logged by the agent or estimated from the price table; sources with no usage in the period are grouped under "Inactive (N)", which opens to list them. By default the card uses the cost an agent logged and the price table only where none was logged; Settings → Pricing → "Always recalculate cost from the price table" uses the table for everything (the CLI keeps `--mode auto|calculate|display`). Sources at the bottom opens Settings on the Sources page, which shows how each source's last scan went and lets you turn each source off (an off source is not read at all; sources added after 0.6 start off); the raw diagnostic text is in `--diagnose` and in Report a problem.

**Claude weekly limit.** Claude's logs do not carry its weekly limit. The simplest way to see it is Settings → Sources → "Claude live weekly limit" (off by default, see Privacy below): the window asks your own Claude Code for it, and your status line stays as it is. Or let Claude Code hand it to a status line command: to see it on the Claude row (and in the text and JSON output as `claudeWeeklyLimit`), choose a data folder, then add this to `~/.claude/settings.json`:

```json
{ "statusLine": { "type": "command", "command": "burndot-cli --statusline" } }
```

Use the full path to `burndot-cli.exe` if it is not on `PATH`. Claude Code then shows `Claude weekly limit 41% used · resets in 2d 3h` under the prompt, and BurnDot saves the percent and reset time in `account-limits.json` in the data folder. If you already have a status line script, keep it and pass its input on with `burndot-cli --statusline --quiet`, which saves without printing. This needs a Pro or Max plan, and it updates only while Claude Code runs on this computer; use on claude.ai or in the cloud counts towards the limit but shows up here only at your next local session. BurnDot reads nothing else from the status line input and stores none of it.

**Theme.** The ball, the card and BurnDot's windows have a light and a dark look. Settings → Theme picks Follow system (the Windows app mode, the default), Dark, or Light. Settings → Ball & appearance shows each skin as a tile with a small live preview of the ball and the card; click one (or move with the arrow keys) and it applies at once. BITE is the default; Pixel is a warm paper-and-ink palette with square corners; each has a light and a dark version. Windows high contrast always uses the system colours.

**Your own skins.** Put a `skin.json` in `<data folder>/skins/<name>/` (the folder name is 1 to 32 characters of lower-case `a`-`z`, `0`-`9`, `-` and `_`), then pick its tile in Settings → Ball & appearance ("Open skins folder" there opens the folder, creating `skins` if it is missing). A skin is data only: colours, three sizes and a pixel mark, no code, images or addresses. BurnDot reads it only from that folder, at start, when Settings opens and when you pick a skin there; it never downloads skins and never writes into `skins`. A skin that fails a check (for example text colours with too little contrast) is not used: BITE is shown and Settings names the reason. [docs/skins.md](docs/skins.md) describes the format, and [docs/examples/skins/pixel/skin.json](docs/examples/skins/pixel/skin.json) is the Pixel skin as a file to start from.

**Command line** (`burndot-cli.exe` on Windows, `burndot` on Linux):

```text
burndot-cli --help
burndot-cli --json
burndot-cli --json --report daily --timezone Asia/Shanghai
burndot-cli --since 20260101 --until 20260131 --timezone UTC
burndot-cli --claude /path/to/claude-config --no-cache
burndot-cli --diagnose
burndot-cli --data-dir C:\path\to\folder --update-prices
```

`burndot.exe` is the window only. Given any argument it prints one line telling you to run `burndot-cli.exe`.

| Flag | Meaning |
| --- | --- |
| `--json`, `-j` | Stable JSON (`schemaVersion` 1) instead of text |
| `--report all\|daily\|weekly\|monthly\|session` | Which section to print |
| `--mode auto\|calculate\|display` | `auto`: Claude, Grok, Pi, Hermes, Cline, OpenCode, Kilo, OpenClaw, oh-my-pi and Forge use a cost recorded in the log (a logged cost of exactly 0 with tokens and a priced model uses the table); Codex, Antigravity, Gemini CLI, Copilot CLI, Qwen Code, Kimi, Amp, Droid, Codebuff, Goose, ZCode, Devin, Mux, Zed, Mistral Vibe and MiniMax Code use the price table; DeepSeek Harness uses its own table. `calculate` always uses the table. `display` uses only recorded costs |
| `--timezone` | `local`, `UTC`, `UTC+8`, `UTC+09:30`, or an IANA name such as `Australia/Adelaide`. An unknown name is an error |
| `--start-of-week` | `monday` (default) through `sunday` |
| `--since`, `--until` | Inclusive dates, `YYYYMMDD` or `YYYY-MM-DD` |
| `--by-agent`, `--no-cost` | Per-agent breakdown; omit cost fields |
| `--speed auto\|standard\|flex\|fast\|ultrafast` | Codex service tier. `auto` uses the tier recorded in the log |
| `--exclude-cn-holidays` | Treat Chinese public holidays as off-peak for DeepSeek |
| `--language en\|zh` | Language of the text summary |
| `--data-dir`, `--portable`, `--remember-data-dir`, `--no-cache` | Where the cache and `prices.json` live, and whether to use the cache. Without `--data-dir` or `--portable`, the `BURNDOT_DATA_DIR` environment variable is used if set, then the folder saved beside the program. Only `burndot-cli` reads `BURNDOT_DATA_DIR`; the window uses the folder chosen in Settings |
| `--claude`, `--codex`, `--grok`, `--pi`, `--dsh`, `--antigravity`, `--gemini`, `--copilot`, `--hermes`, `--qwen`, `--kimi`, `--amp`, `--droid`, `--codebuff`, `--cline`, `--goose`, `--opencode`, `--kilo`, `--zcode`, `--openclaw`, `--omp`, `--devin`, `--mux`, `--zed`, `--forge`, `--vibe`, `--minimax` | Read these directories instead of the defaults (repeatable) |
| `--statusline`, `--quiet` | Run as a Claude Code status line: save Claude's weekly limit in the data folder and print it (`--quiet`: save only). See "Claude weekly limit" above |
| `--diagnose` | Show the home directory, each searched folder, file counts, unopened logs, and per-source timing. No writes, no network |
| `--update-prices`, `--price-url` | Download a public price list (see Privacy) |

Exit codes: `0` ok (no logs is ok), `1` bad arguments, `2` bad timezone, mode, or week start, `3` price update failed or no data folder.

## Privacy

- **No telemetry, no analytics, no anonymous ID.** Usage is never uploaded.
- **Offline by default.** The price table is embedded in the program (a subset of LiteLLM's public price list, MIT, plus a few list prices from the Z.ai, Alibaba Cloud, Kimi and MiniMax pricing pages that LiteLLM lacks).
- **The only network request** happens when you ask for it: `--update-prices`, or Settings → Update prices. It is an HTTPS GET of the public price list from `raw.githubusercontent.com` (default `https://raw.githubusercontent.com/BerriAI/litellm/main/model_prices_and_context_window.json`; you can pass another `https` URL with `--price-url`). That server, and anything on the network path, can see your IP address and that a BurnDot client fetched the file. Nothing about your usage is sent. The download is capped at 32 MB and is checked for usable price rows before it replaces `prices.json`.
- **Local files.** Nothing is written until you choose a data folder or portable mode. Then it writes `usage-cache.json`, `settings.json`, `prices.json` and, if you set up the Claude status line, the Claude live weekly limit, the Antigravity quota or the Codex live weekly limit, `account-limits.json` and its empty lock file `account-limits.json.lock` there, plus a `burndot-home.txt` pointer next to the program. It does not fall back to AppData or `~/.config`. In the roaming and local AppData folders BurnDot reads only the usage files listed above for the sources you turn on, read-only. Delete the folder and the pointer file to remove everything.
- **Antigravity weekly quota (off by default).** Turn it on in Settings → Sources and the window runs the official `agy usage --json` command every 15 minutes and when you press Refresh (agy 1.5.22 or newer, found on `PATH`). agy goes online to Google with its own login, the same as when you use it; BurnDot does not read agy's token, keyring or files, and does not go online itself. The weekly percent and reset time are saved in `account-limits.json`. If agy asks you to sign in, is too old, or its reply shows a model turn, BurnDot stops asking until you turn the setting off and on.
- **Claude live weekly limit (off by default).** Turn this on in Settings → Sources and the window starts your own Claude Code (`claude` found on `PATH`) every 15 minutes and when you press Refresh, in print mode with `--no-session-persistence --strict-mcp-config --setting-sources project`, in the data folder. BurnDot sends it only two control requests, `initialize` and `get_usage`, and never a prompt, so no model turn runs and nothing is billed; Claude Code ends right after the reply. Claude Code goes online with its own login; BurnDot reads none of its credentials or files, does not write a transcript, and does not touch your status line or hooks. `get_usage` is marked experimental by Claude Code, so a future version may change it. If Claude is missing, has no plan limits (signed out or an API key), refuses the request, or ever answers with a model turn, BurnDot stops asking until you turn the setting off and on.
- **Codex live weekly limit (off by default).** Codex's weekly limit normally comes from its own logs, so it changes only after you use Codex on this computer. Turn this on in Settings → Sources and the window asks the official `codex app-server` (found on `PATH`) for the account's limits every 15 minutes and when you press Refresh, so Codex Cloud use shows too. Codex goes online with its own login; BurnDot sends only `initialize` and `account/rateLimits/read`, reads no Codex file such as `auth.json`, and ends the app-server right after the reply. If Codex is missing or refuses (signed out, or an API key), BurnDot stops asking until you turn the setting off and on.
- **Skins are data only.** A local skin is a JSON file of colours and sizes that you put in `skins` in the data folder. BurnDot only reads it, does not follow links or junctions there, and never downloads skins or writes into that folder.
- **Your logs are only read**, never modified. Symlinks and junctions inside log folders are not followed (a log folder that is itself a link, such as a linked `~/.claude`, is read). Files that look like credentials (`auth.json`, cookies, tokens, keys) are not opened, and Codex `config.toml` is not read.
- **Report a problem** builds a diagnostic on your machine, removes your home directory, other full paths, the account name, and transcript-like lines, and shows exactly that text, read-only, for you to copy or save as a file. BurnDot never sends it; "Open GitHub" opens a blank new-issue page, and the report goes there only if you paste it. Open it from the tray menu, Settings → About, or a "Scan failed" notice on the card.

`scripts/check_privacy.py` and a unit test scan the sources for telemetry names and for HTTP clients outside `src/price_update.cpp`. That is a text check, not a proof; read the code if you need certainty.

## Build from source

Requirements: CMake 3.20+, a C++20 compiler, Python 3 (the price and time zone tables are embedded at build time). Building the programs on Linux needs libcurl, because the price-update code (`burndot_net`) links it. The core library and the tests that do not update prices do not: configure with `-DBURNDOT_WITH_NET=OFF`.

**Windows, MSVC (Visual Studio 2022):**

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

This produces `build\Release\burndot.exe` and `burndot-cli.exe`. `scripts\package_windows.ps1` builds a release zip with the license files (see "Releasing" in `CONTRIBUTING.md`).

**Windows, MinGW cross-compile from Linux:**

```sh
cmake -S . -B build-mingw -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-toolchain.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw
```

**Linux (CLI and tests):**

```sh
sudo apt install build-essential cmake ninja-build python3 libcurl4-openssl-dev
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build
./build/burndot_tests
./build/burndot_net_tests
./build/burndot --help
```

Without libcurl, the same core tests (no CLI, no price-update tests):

```sh
cmake -S . -B build -G Ninja -DBURNDOT_WITH_NET=OFF
cmake --build build
./build/burndot_tests
```

**Inside another CMake project:** add this directory with `add_subdirectory` or FetchContent at a tag and link `burndot_core` and `burndot_platform` (`burndot_net` too with `BURNDOT_WITH_NET=ON`). BurnDot's tests are then not built unless you set `BURNDOT_BUILD_TESTS=ON`. The C++ headers can change in any release before 1.0; the JSON output is the stable interface.

The unit tests use synthetic logs only. On Windows run them with `ctest --test-dir build -C Release`. `burndot_tests` does not link the price client; `burndot_net_tests` does. The tests that drive the command-line program through a shell (`tests/test_cli.cpp`) are built on Linux only, and only together with the CLI.

## What is and is not verified

- The unit tests (synthetic logs) pass on Linux with GCC.
- The Windows executables build with MSVC 2022. An earlier hand check of the previous window on one Windows PC covered start-up, the card, Details, the report window, and the timezone box.
- The redesigned look was looked at by hand by the maintainer on one Windows 11 PC, with no major problems found: the ball, the card, the outlines of the period tabs, the dark and light themes, and the Theme setting. The tray and taskbar icon were checked for legibility.
- **Not verified:** screen readers (Narrator), display scales other than the maintainer's (the 100/125/150/200% DPI matrix), mixed-DPI monitors, a left-side taskbar, small work areas, high-contrast mode with the new look, reduced-motion mode, the usual-pace arrow on the live ball (seen only in offscreen renders), the drag/dock behavior in every case, Windows 10, and ARM64.
- Totals were compared with ccusage 20.1.2 on synthetic logs for Claude, Codex, Pi, and DeepSeek Harness. They matched for tokens; known differences are listed under Known differences. No speed comparison was made and none is claimed.

## Known differences and limits

- DeepSeek prices use the official page as of 2026-12-01. `deepseek-chat` and `deepseek-reasoner` have no price and count as $0 (they are flagged, not guessed). Reasoning tokens are not billed again. The Chinese holiday table covers 2026 and 2027.
- Weeks start on Monday by default (ccusage's Claude weekly report starts on Sunday; use `--start-of-week sunday`).
- BurnDot skips Claude rows marked `isApiErrorMessage`; ccusage 20.1.2 counted them.
- BurnDot accepts ISO-8601 and unix timestamps in Grok logs; ccusage 20.1.2 rejected the formats used in the synthetic test logs, so Grok totals can differ.
- JSON daily rows use `period` (ccusage uses `date`) and always carry `schemaVersion`.
- Codex `config.toml` is never read, so a service tier set only there is treated as standard unless the log records it.
- Pi's `cacheWrite1h` is not priced separately.
- Gemini CLI: only the chat files under each project's `chats/` folder are read, never `logs.json` (your typed prompts) or the settings and sign-in files in `~/.gemini`. The prompt count includes the cached part, which is split out as cache read; thinking tokens count as output. A rewound reply still counts, since its tokens were spent. A chat resumed from an older `.json` file is counted once.
- Hermes Agent: BurnDot opens `state.db` read-only and reads only the token and cost columns of its `sessions` table, never messages, titles or anything else in `~/.hermes`. It never writes to the database and never creates files beside it. Hermes keeps one total per session, so a session's whole usage is dated when it started. The cost is the one Hermes logged: the provider's charge when it reported one, otherwise Hermes's own estimate.
- Copilot CLI: only each session's `events.jsonl` is read, and in it only the usage receipts (`session.usage_record`) and the per-model totals written at shutdown, never your prompts, the replies, or Copilot's settings and sign-in. Each receipt counts once, also when a resumed session's file repeats it; a session's shutdown totals count only when its file has no receipts (older Copilot CLI versions). The input count includes cache reads and writes, which are split out. Copilot bills by plan and premium requests, so the cost is what the same tokens would cost at the model's API price. The optional OpenTelemetry export is not read.
- Qwen Code: only the chat files (`<session id>.jsonl`) in each project's `chats/` and `chats/archive/` folders are read, and in them only the replies' token counts, never your prompts, the replies' text, the prompt ledger, or Qwen Code's settings and sign-in files. The prompt count includes the cached part, which is split out as cache read. Thinking counts as output once: inside the reply count when the provider includes it there, on top when the total says so. A record that only has a total is counted but not priced. A chat copied by `/branch`, or seen in both `chats/` and `chats/archive/` while it is archived, counts once. Qwen models use Alibaba Cloud Model Studio's international list prices. Models such as `qwen3-coder-plus` cost more per token as the prompt grows; each request is priced at the band its prompt falls in, as Alibaba bills it. Qwen Code's own aliases such as `coder-model` have no list price and are flagged as unpriced.
- Kimi: only each session's `wire.jsonl` is read, and in it only the usage lines (Kimi Code's `usage.record`, Kimi CLI's `StatusUpdate` token counts), never your prompts, the replies, the session's `context.jsonl`, or Kimi's config file, which can hold API keys. Kimi Code writes one record per model request (a turn's step, a prompt prediction, a compaction), each in the file of the agent that made it, so each counts once. Kimi CLI's usage lines do not name the model and the config file is not read, so those tokens show under "unknown" with no cost; a step reported twice counts once. Kimi models use Moonshot's list prices; the Kimi Code plan's `kimi-for-coding` has no list price and is flagged as unpriced.
- Amp: only the thread files (`T-*.json`) in Amp's `threads/` folder are read, and in them only the token counts, never your prompts, the replies, or Amp's settings and `secrets.json`. A thread written by an older Amp keeps a usage ledger, one entry per model call; BurnDot reads that once and takes the cache counts from the message it points to. Newer threads keep the counts on each reply. A count that only gives a total is counted but not priced. Amp bills in credits, so the cost is what the same tokens would cost at the model's API price. A thread is rewritten as it grows; one caught half written is skipped until the next scan.
- Droid: only each session's `<id>.settings.json` is read, and in it only the model, the provider-lock time and the token totals, never the session's `.jsonl` (your prompts and the replies) or Factory's settings and sign-in files. Droid keeps one running total per session, so a session's whole usage is dated when it started (the provider-lock time, or the file's last change when that is missing). Thinking tokens are on top of the output count and are billed as output. A model Droid did not record shows as "unknown" with no cost. A session found in two folders counts once, the latest copy. Droid bills by plan, so the cost is what the same tokens would cost at the model's API price.
- Codebuff: only each chat's `chat-messages.json` is read, and in it only the assistant messages' token counts, model and time, never your prompts, the replies' text, `run-state.json`, or Codebuff's settings and sign-in files. A message keeps its usage in one of three places, depending on the version and the provider; the first one found counts. An OpenAI-style prompt count includes its cached part, which is split out as cache read; the AI SDK's `cachedInputTokens` is split out the same way when the total or the model shows it is inside the input. Codebuff bills in credits, which are not read: the cost is what the same tokens would cost at the model's API price, and a message that only has credits is not counted. The same chat name in two channels (stable, dev, staging) is two chats.
- Cline and Roo Code: only each task's `ui_messages.json` and each Cline CLI session's `<id>.messages.json` are read, and in them only the finished model requests' token counts, cost, model and time, never your prompts, the replies, the task's conversation history or metadata, or the extensions' settings. Requests still running, and rollups of deleted or sub-agent requests, are not counted. The cost is the one Cline logged. OpenAI-style providers (OpenAI, OpenRouter, DeepSeek, Gemini and others) report the input with its cached part inside, which is split out using the provider Cline records with each request; older versions record no provider, and their requests are read as Anthropic-style, so on an OpenAI-style provider their cache can be counted twice. A request without a recorded model shows as "unknown".
- Goose: BurnDot opens `sessions/sessions.db` read-only and reads only each session's token totals, model, provider, start time and working folder (shown as the project's last folder name), never messages, names, recipes or anything else in Goose's folders. It never writes to the database or creates files beside it. Goose keeps one total per session, so the usage BurnDot first finds for a session is dated when it started. With a data folder (the usage cache), what a session adds after that is dated when a later scan finds the database changed, so a session that runs over several days is spread over them. Goose counts cached tokens inside input, so BurnDot takes Goose's cache read and cache write counts out of input. Databases from older Goose versions have no cache counts: their input is all priced as fresh input, so the cost of a session that used the cache can be shown too high.
- OpenCode: BurnDot opens `opencode.db` read-only and, for each assistant step and context compaction, reads only the token counts, cost, model, provider, time and session (with the session's working folder, shown as the project's last folder name). SQLite picks these fields out of each message inside the query, so your prompts, the replies and tool calls never reach BurnDot; it never writes to the database or creates files beside it. A message that both the older `message` table and the current `session_message` table hold counts once, and a fork's copies of its parent's messages are not counted again. OpenCode's output count excludes reasoning, so BurnDot adds the reasoning tokens to output. Steps that ran through OpenCode's Claude Code provider (`claude-agent`) are left out, because Claude Code logs them itself and the Claude source reads that log. OpenCode keeps its data in `~/.local/share/opencode` on Windows too. Usage that OpenCode records only as events, such as generating session titles, is not read.
- Kilo CLI: a fork of OpenCode with OpenCode's older tables, read the same way and with the same limits from `kilo.db`. The Kilo Code editor extension now runs on Kilo CLI and keeps its sessions there too; tasks from older versions of the extension (Cline-style task folders) are not read.
- ZCode: BurnDot opens `cli/db/db.sqlite` read-only and reads only the completed rows of its `model_usage` ledger (ids, start time, model, provider, token counts) and each session's working folder (shown as the project's last folder name), never prompts, content or raw usage. It never writes to the database or creates files beside it. ZCode counts cached tokens inside input, so the cache reads and writes are taken out of input. ZCode records no cost, so the price table is used, with Z.ai's list prices for GLM models. Z.ai lists cache storage as free, so cache writes are priced as input.
- OpenClaw (formerly Clawdbot and Moltbot): only the session transcripts in each agent's `sessions/` folder (including the `.deleted` and `.reset` copies OpenClaw keeps) and, since OpenClaw 2026.9, each agent's `openclaw-agent.sqlite` are read, and in them only the assistant messages' token counts, cost, model, provider and time and the model changes. The database is opened read-only, and SQLite picks those fields out of each event inside the query, so message text never reaches BurnDot. OpenClaw's config, credentials and agent workspaces are never read. A transcript line that `openclaw doctor --fix` copied into the database counts once, using the database copy.
- oh-my-pi (omp): only the session transcripts are read, and in them only the assistant messages' and side-model calls' (`model_usage`) token counts, cost, model and time, plus the session header's working folder (shown as its last folder name). Lines without a usage field are skipped before they are parsed, so prompts, replies and tool output are not decoded. omp's settings, sign-in and blob store are never opened. A subagent's usage is counted from its own transcript, not again from the task result in its parent. Forks, branches and `/tan` clones copy their parent's calls; each call counts once, with its recorded cost. Provider-side orchestration tokens are added to input, output and cache reads.
- Devin: BurnDot opens Devin CLI's `cli/sessions.db` read-only and, for each assistant step, reads only the request id, model, time and token counts, with the session's working folder (shown as the project's last folder name). SQLite picks these fields out of each step inside the query, so your prompts, the replies, tool calls and thinking never reach BurnDot; it never writes to the database or creates files beside it. Devin often stores a step twice, side by side, with the same request id and the same counts, so each request counts once; its cache keep-alive requests are real requests and count. The `transcripts` folder is not read: it is an export of the same steps. Devin records no cost, so the price table is used. A model's thinking level (`claude-opus-5-5-medium`) is priced at its base model, as for Antigravity; Devin's own SWE models are not in the table and are flagged as unpriced.
- Mux (coder/mux, now named Xum): only each workspace's `chat.jsonl`, `chat-archive.jsonl` and `headless-usage.jsonl` are read, and the same files of finished sub-agents that Mux copies under `subagent-transcripts/`; in them only each reply's token counts, model and time, the model calls made by its tools, and the background calls (titles, status lines, memory), never your prompts, the replies, tool output, or Mux's `config.json`, secrets and other files. Input includes the cache reads and writes and is split into the three (an Anthropic row written before Mux moved to the AI SDK 6 in February 2026 kept them outside input, and is read that way); output includes the reasoning, which is billed as output. A call copied into a fork, into the archive while Mux rotates it, or into a sub-agent's archived transcript counts once. Mux records which provider served a model (`anthropic:claude-sonnet-4-5`); the price is the model's API price whatever the provider charged.
- Zed: BurnDot opens Zed's `threads/threads.db` read-only and, for each agent thread, reads only its running token totals (`cumulative_token_usage`), model, last update and first folder (shown as the project's last folder name), never the messages, the summary or Zed's settings. Each thread's data is zstd-compressed JSON that has to be decompressed whole, but nothing else in it is kept. Zed keeps no time per request, so the usage BurnDot first finds for a thread is dated when the thread was last updated. With a data folder (the usage cache), each later scan dates only what the thread added since the scan before at the thread's new update time, under the model it had then, so continuing a thread no longer moves its earlier usage to today. The dates come from when BurnDot scanned: without a data folder, after the cache is deleted, or on another computer, a thread's usage lands on its last update again. Totals that went down (a thread reset or replaced) are dated whole at the last update. A sub-agent is a thread of its own. Zed's hosted models and other providers bill differently, so the cost is what the same tokens would cost at the model's API price.
- Forge: BurnDot opens Forge's `.forge.db` read-only. SQLite picks each message's token counts (`usage`) and model out of the stored conversation, so the messages, titles and Forge's settings never reach BurnDot. The prompt count includes cache reads (`cached_tokens`, shown as cache reads) and cache writes (Forge does not report those apart, so they count as input). A count Forge only estimated is skipped. The cost is the one the provider reported when Forge stored it, otherwise the model's API price. Forge keeps no time per message, so a message is dated when its conversation was last updated as of the first scan that finds it. With a data folder (the usage cache), messages earlier scans found keep their dates when the conversation continues; without one every message of a conversation is dated at its last update. Messages a compaction replaced are no longer counted.
- Mistral Vibe: BurnDot reads one running total per session. For a Vibe 2 session it reads `stats` in `meta.json` (`session_prompt_tokens`, `session_completion_tokens`, `session_cached_tokens`). For a Vibe 3 session it reads `committed_token_usage` in the `checkpoint.json` of the latest saved generation, and the model name from the session's `meta.json`. It keeps only those counts, the model and the times. The messages (stored apart in Vibe 3), titles, folders and Vibe's config are never kept. Cached tokens are shown as cache reads. Vibe reports no cache writes. Vibe 3 counts only the replies the session kept, so a reply that was discarded (after an interrupt or a retry) is not counted. Vibe keeps no time per request, so a session's whole usage is dated when it was last saved (Vibe 2: its end time). A sub-agent is a session of its own. A session folder set by `save_dir` in Vibe's config is not found on its own; pass it with `--vibe`. A session that a newer Vibe stores in another layout is not read yet. Costs use Mistral's list prices. Vibe 2 names the model by Vibe's alias: `devstral-2` is priced as Devstral 2 and `devstral-small` as Devstral Small; a local model (`local`) has no price and is flagged as unpriced.
- MiniMax Code (the `mcode` command line and the desktop app): BurnDot opens `v2/sqlite/runtime-state.sqlite` read-only and reads only its `local_runtime_token_usage` rows, one per model call (session, model, time and token counts), and each session's working folder (shown as the project's last folder name), never messages, titles, the raw usage, MiniMax's `config.yaml` or its sign-in. Input excludes the cache reads and writes, and output includes the reasoning. MiniMax Code logs a cost of 0 for providers you add yourself, so the price table is used for every row, with MiniMax's list prices for its own models; an M Plan subscription bills differently. MiniMax lists no cache write price for M3 and later, so there cache writes are priced as input. Not counted: calls MiniMax Code does not log there (such as compacting a session), turns it deletes when you rewind a session, and usage from versions before the `v2` folder. A profile's folder (`~/.minimax-<profile>`) is not found by itself; name it with `--minimax`.
- Antigravity: only the plain-text transcripts are read, not the conversation databases or the encrypted `.pb` files of older versions. The transcript has no cache-write count, and its output tokens include thinking tokens (both are billed at the output rate, so the cost is unaffected). A model's thinking level (`gemini-3.8-flash-high`, `claude-opus-5-5-medium`) is priced at its base model. Older `agy` builds wrote transcripts without token counts; those steps are not counted. Antigravity plans are usually a subscription, so the cost is what the same tokens would cost on the Gemini API.
- Large Codex logs: Codex logs are read as a stream, so a rollout of any size is counted without loading it whole into memory. A single line longer than 64 MB is skipped with a warning. Other sources still skip a log larger than 512 MB.
- Windows: BurnDot loads DLLs only from System32, so a DLL planted next to the program is never loaded. A third-party input method that runs inside BurnDot (for example Sogou, QQ, WeChat or Baidu input) may then miss its own helper DLLs, and typing into the Settings window may not work with it. Microsoft Pinyin was checked and works. This is a known issue; please report it if it affects you.

## Contributing, security, license

See [CONTRIBUTING.md](CONTRIBUTING.md), [SECURITY.md](SECURITY.md), and [CHANGELOG.md](CHANGELOG.md). BurnDot is MIT licensed ([LICENSE](LICENSE)); bundled third-party code and data are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

All project documentation is in English. Translated READMEs are separate files named `README_<LANG>.md`; a Chinese one is in [README_CN.md](README_CN.md). If a translation and this file disagree, this file is correct.
