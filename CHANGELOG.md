# Changelog

All notable changes are listed here, newest first. Costs are estimates.

## Unreleased

## 0.9.0 - 2026-12-22

MiniMax Code is a new source, MiniMax models, Claude Opus 5.6 and Claude Sonnet 5.6 now have a cost, Antigravity chats started from Orca are counted, and a forked Codex session is no longer counted twice.

Added:

- MiniMax Code is a new source, off by default. BurnDot opens `v2/sqlite/runtime-state.sqlite` in its data folder (`~/.minimax`, `MINIMAX_DATA_DIR` or `--minimax` to choose another folder) read-only and reads only each model call's token counts, model and time and the session's folder, never messages, titles or MiniMax's settings (#364).
- MiniMax models (M2 to M4) now have a cost in every source instead of showing "no price". MiniMax-M4 is $0.80 input, $0.05 cache read and $3.10 output per million tokens; MiniMax-M3 doubles for a request above 512K input tokens (#365).

Fixed:

- Claude Opus 5.6 now has a cost instead of showing "no price": $4 input, $0.20 cache read, $5 cache write (5 minutes; $8 for 1 hour) and $20 output per million tokens, the same as Claude Opus 5.5 (#358).
- Claude Sonnet 5.6 now has a cost instead of showing "no price": $2 input, $0.10 cache read, $2.50 cache write (5 minutes; $4 for 1 hour) and $10 output per million tokens, the same as Claude Sonnet 5.5 (#360).
- Antigravity chats started from Orca are now counted. Orca runs `agy` with a store of its own for each chat (`orca/agy-sessions/<chat>` in the roaming AppData folder, `~/.config` or `~/Library/Application Support`, or `~/.gemini/sessions/<chat>`), which BurnDot did not look in (#354).
- Codex: a forked or sub-agent session is no longer counted twice when its parent had logged the same token count twice in a row. The fork's copy of the parent's history could not be lined up with the parent, so the rest of the copy was counted again and BurnDot warned "copied history could not be aligned" (#356).

## 0.8.1 - 2026-12-12

GPT-6.3 Astra and Antigravity subagents now have a cost, the weekly-limit switches hide the limit at once, and Chinese text writes token.

Changed:

- Chinese text: "token" is no longer translated as 令牌 ("access token"). The app and README_CN now write token, the word Chinese model vendors use in their consoles and docs (#345).

Fixed:

- GPT-6.3 Astra (released 2026-12-11) now has a cost instead of showing "no price": $8 input, $0.40 cache read and $40 output per million tokens, with OpenAI's long-prompt rate above 272K tokens, the same as GPT-6.2 Astra (#350).
- Windows: turning off "Codex live weekly limit", "Claude live weekly limit" or "Antigravity weekly quota" in Settings → Sources now hides that source's weekly limit in the card and in Details at once, including a limit read from Codex's logs, the Claude status line or an earlier check. Turning it on shows it again. The command line is unchanged (#344).
- Antigravity subagents (such as the browser subagent) now have a cost. Antigravity logs their model as `gemini-4-hydrogen-tiered-high` or `-tiered-xhigh` (older builds: `gemini-3.8-flash-tiered`), which is Gemini 4 Hydrogen (or Gemini 3.8 Flash) and is now priced as that model instead of showing "no price" (#346).

## 0.8.0 - 2026-12-08

BurnDot can now be added to another CMake project as a library, GLM, Qwen, Kimi and Mistral models have a cost, and a batch of fixes for Details, file saving and three sources.

Changes that may surprise you after 0.7.0 (allowed in a `0.y` minor release, see CONTRIBUTING.md):

- Windows: most sources have new default colours (Claude Code keeps its colour; skin files keep theirs).
- Zed, Forge and Goose usage found from now on is dated by the scan that first sees it, so new usage no longer jumps to a thread's last update.

Changed:

- Windows: new default source colours in both built-in skins. With 26 sources several had nearly the same hue; now any two differ clearly in lightness or colour, also for red-green colour blindness, and every one keeps 3:1 contrast on the window in dark and light mode. Claude Code keeps its colour. Skin files keep the colours they set or had (#285).
- OpenCode, Kilo and OpenClaw databases are read with much less work: each message's JSON is now checked once instead of once per field. A synthetic 830 MB OpenCode database took about 0.8 s to read instead of 2.8 s, and the counts are the same (#298).
- Zed, Forge and Goose keep no time per request, only running totals. With a data folder, BurnDot now dates what each scan finds added since the scan before, instead of moving a whole Zed thread or Forge conversation to its last update each time it continues (Goose: instead of putting a whole session on its start). Usage from before the first scan with this version still sits on one day, and without a data folder the old dating stays (#319).

Added:

- GLM (ZCode), Qwen (Qwen Code) and Kimi models now have a cost: list prices from Z.ai, Alibaba Cloud Model Studio (international) and Moonshot. Qwen models whose price grows with the prompt, such as `qwen3-coder-plus`, are priced per request at the band the prompt falls in. Plan aliases with no list price, such as `kimi-for-coding` and `coder-model`, are still flagged as unpriced (#301).
- Another CMake project can add BurnDot with `add_subdirectory` or FetchContent and link the `burndot_core` and `burndot_platform` libraries (and `burndot_net`). It failed at configure time before. BurnDot's tests are left out there unless the project sets `BURNDOT_BUILD_TESTS=ON`. The C++ headers may still change in any release before 1.0, so pin a tag; the JSON output remains the stable interface (#340).
- Mistral Vibe sessions now have a cost: Mistral models (Mistral Medium and Large, Devstral, Codestral and others) use Mistral's list prices, and Vibe 2's `devstral-2` and `devstral-small` aliases are priced as Devstral 2 and Devstral Small (#321).

Fixed:

- Windows: in the Pixel skin, the Details chart's scale, the day under the mouse and the dates under the bars use the same pixel letters as the window's other small text. They were a smaller set that hardly grew at 150% (#275).
- Windows: in Details, a project or model whose cost leaves out unpriced tokens now has a note under its table that the highlighted cost is too low, and Narrator says it with the row. The cost split's "Logged cost" row is now "Logged by tools" and sits apart from the token rows (#274).
- Two programs saving the same BurnDot file at once (for example the weekly limits, written by every Claude Code status line and by the window) no longer clash over one temporary file, which on Windows could print "Could not create the temporary file" (#237).
- Weekly limits saved at the same moment by different tools (a Claude Code status line and the window's Codex or Antigravity check) no longer drop each other: they take turns through an empty `account-limits.json.lock` file in the data folder. On Windows, saving no longer fails while the window is reading the limits (#328).

## 0.7.0 - 2026-12-06

Twenty new log sources (all off until you turn them on), account weekly limits for Claude, Codex and Antigravity, and a Details window with your usage over 7, 30 or 90 days.

Changes that may surprise you after 0.6.1 (allowed in a `0.y` minor release, see CONTRIBUTING.md):

- Windows: a source turned off in Settings → Sources is no longer read at all, so its numbers are gone until you turn it on again (it was only left off the ball and card).
- Windows: the card's footer button is Details again and opens the new Details window; source status stays on Settings → Sources.

Changed:

- Windows: a source turned off in Settings → Sources is no longer read at all, not only left off the ball and card, and its weekly-quota probe does not run. Its row says "Off, not read", and turning it on scans it. Sources added from now on start off; the six existing sources keep their setting (#247).

Added:

- Gemini CLI is a new source, off by default: turn it on in Settings → Sources. BurnDot reads only the chat files under `~/.gemini/tmp/*/chats/` (`GEMINI_DATA_DIR` or `--gemini` to choose another folder), never `logs.json` with your typed prompts or Gemini's settings and sign-in files, and prices them with the Gemini rows in the price snapshot (#249).
- GitHub Copilot CLI is a new source, off by default. BurnDot reads only `~/.copilot/session-state/*/events.jsonl` (`COPILOT_HOME` or `--copilot` to choose another folder), and in it only the usage receipts and shutdown totals, never prompts, replies or Copilot's settings and sign-in. Each call counts once, also when a resumed session repeats it (#251).
- Hermes Agent is a new source, off by default, and the first one read from SQLite. BurnDot opens `~/.hermes/state.db` read-only (`HERMES_HOME` or `--hermes` to choose another home), reads only the token and cost columns of each session, never messages, and never writes to the database or creates files beside it (#261).
- Qwen Code is a new source, off by default. BurnDot reads only the chat files under `~/.qwen/projects/*/chats/` and `chats/archive/` (`QWEN_RUNTIME_DIR`, `QWEN_HOME` or `--qwen` to choose another folder), and in them only the replies' token counts, never prompts, reply text or Qwen Code's settings and sign-in. A reply copied by `/branch` or seen while a chat is archived counts once (#250).
- Kimi CLI and Kimi Code are a new source, off by default. BurnDot reads only `wire.jsonl` under `~/.kimi/sessions/` and `~/.kimi-code/sessions/` (`KIMI_SHARE_DIR` or `--kimi` to choose another folder), and in it only the usage lines, never prompts, replies or Kimi's config file. Kimi CLI does not log the model, so its tokens show as "unknown" (#252).
- Amp is a new source, off by default. BurnDot reads only the thread files `~/.local/share/amp/threads/T-*.json` (`AMP_DATA_DIR` or `--amp` to choose another folder), and in them only the token counts, never prompts, replies or Amp's settings and secrets. A thread's usage ledger and its messages describe the same calls and count once (#253).
- Factory Droid is a new source, off by default. BurnDot reads only each session's `~/.factory/sessions/**/<id>.settings.json` (`DROID_SESSIONS_DIR` or `--droid` to choose another folder), and in it only the model and the session's token totals, never the conversation or Factory's settings and sign-in. A session is dated when it started (#254).
- Codebuff is a new source, off by default. BurnDot reads only `chat-messages.json` under `~/.config/manicode*/projects/*/chats/*/` (`CODEBUFF_DATA_DIR` or `--codebuff` to choose another folder), and in it only the assistant messages' token counts, never prompts, reply text or Codebuff's settings and sign-in (#255).
- Cline and Roo Code are a new source, off by default. BurnDot reads only each task's `ui_messages.json` and each Cline CLI session's `<id>.messages.json` under `~/.cline` and the editors' extension storage (`CLINE_DATA_DIR` or `--cline` to choose another folder), and in them only the finished requests' token counts, cost and model, never prompts, replies or settings (#256).
- Goose is a new source, off by default. BurnDot opens `~/.local/share/goose/sessions/sessions.db` read-only (`GOOSE_PATH_ROOT` or `--goose` to choose another folder), reads only each session's token totals and model, never messages, and never writes to the database or creates files beside it (#260). Goose counts cached tokens inside input, so its cache read and write counts are taken out of input and priced as cache (#295).
- On Windows, Cline, Roo Code and Goose are also found in their default folders under `%APPDATA%` (the editors' `User\globalStorage` and `Block\goose\data`), read-only and only when the source is on. That is the only place BurnDot reads in AppData (#304).
- OpenCode is a new source, off by default. BurnDot opens `~/.local/share/opencode/opencode.db` read-only (`OPENCODE_DATA_DIR` or `--opencode` to choose another folder) and reads only the usage fields of assistant steps and compactions, picked out by SQLite inside the query, never message text; it never writes to the database or creates files beside it (#258).
- Kilo CLI is a new source, off by default. BurnDot opens `~/.local/share/kilo/kilo.db` read-only (`KILO_DATA_DIR` or `--kilo` to choose another folder) and reads it like OpenCode's older tables (#259).
- ZCode is a new source, off by default. BurnDot opens `~/.zcode/cli/db/db.sqlite` read-only (`ZCODE_HOME` or `--zcode` to choose another folder) and reads only the completed rows of its usage ledger, with cached tokens taken out of input (#262).
- OpenClaw (formerly Clawdbot and Moltbot) is a new source, off by default. BurnDot reads its agents' session transcripts and, read-only, each agent's `openclaw-agent.sqlite` (`OPENCLAW_DIR` or `--openclaw` to choose another folder), only usage and model fields, and counts an event that both hold once (#263).
- oh-my-pi (omp) is a new source, off by default. BurnDot reads only its session transcripts under `~/.omp` (profiles and the XDG data folder too; `PI_CONFIG_DIR` or `--omp` to choose another folder), only usage and model fields, counts subagents from their own transcripts, and counts a call that a fork copied once (#311).
- Devin is a new source, off by default. BurnDot opens Devin CLI's `cli/sessions.db` read-only (under `%APPDATA%\devin` on Windows and `~/.local/share/devin` on Linux; `DEVIN_DATA_DIR` or `--devin` to choose another folder) and reads only the usage fields of assistant steps, picked out by SQLite inside the query, never message text; a request Devin stores twice counts once (#306).
- Mux (coder/mux, now named Xum) is a new source, off by default. BurnDot reads only each workspace's `chat.jsonl`, `chat-archive.jsonl` and `headless-usage.jsonl` under `~/.xum/sessions/` (also `~/.mux` and `~/.cmux`; `XUM_ROOT`, `MUX_ROOT` or `--mux` to choose another folder), and in them only the usage of each reply, tool model call and background call, never prompts, replies or Mux's config. A call copied into a fork, the archive or a finished sub-agent's transcript counts once (#307).
- Zed's agent is a new source, off by default. BurnDot opens `threads/threads.db` in Zed's data folder read-only (`~/.local/share/zed`, or `Zed` in the local app data folder on Windows; `ZED_DATA_DIR` or `--zed` to choose another folder) and reads only each thread's running token totals, model and last update, never the messages or Zed's settings. Zed keeps no time per request, so a thread's usage is dated when it was last updated (#308).
- Forge is a new source, off by default. BurnDot opens Forge's `.forge.db` (in `~/.forge`, the older `~/forge`, or `FORGE_CONFIG`; `--forge` to choose another folder) read-only and reads only each message's token counts, cost and model, never the messages, titles or Forge's settings. Forge keeps no time per message, so a conversation's usage is dated when it was last updated (#309).
- Mistral Vibe is a new source, off by default. BurnDot reads each session's running token totals under `~/.vibe/logs/session` (`VIBE_HOME` or `--vibe` to choose another folder): `stats` in a Vibe 2 session's `meta.json`, and the committed totals in the latest saved checkpoint of a Vibe 3 session. It keeps only those counts, the model and the times, never the messages, titles or Vibe's config. Vibe keeps no time per request, so a session's usage is dated when it was last saved (#310).
- Codex weekly limit: open the Codex row in the card to see how much of the weekly limit is used and how long until it resets, read from Codex's own logs. It is as fresh as your last Codex run, so the line says how old it is, and says the limit has reset once the reset time has passed. The text output prints the same line and the JSON summary has `codexWeeklyLimit` (#230).
- Claude weekly limit: set `burndot-cli --statusline` as Claude Code's status line and the Claude row shows how much of the weekly limit is used and when it resets; the status line shows it too. Saved in `account-limits.json` in the data folder; the JSON summary has `claudeWeeklyLimit`. Only while Claude Code runs on this computer (#233).
- Antigravity weekly quota (off by default): Settings → Sources → "Antigravity weekly quota" runs the official `agy usage --json` every 15 minutes and on Refresh, and the Antigravity row shows the weekly percent and reset time. This includes Remote Agents that run in Google's cloud and leave no local log. agy uses its own login; BurnDot reads none of its files. The JSON summary has `antigravityWeeklyLimit` (#234).
- Claude live weekly limit (off by default): Settings → Sources → "Claude live weekly limit" asks your own Claude Code for the account's weekly limit every 15 minutes and on Refresh, with Claude Code's `get_usage` control request and no prompt, so nothing is billed and your status line (for example another tool's) stays as it is. Claude Code uses its own login; BurnDot reads none of its files. The `--statusline` way still works (#322).
- Codex live weekly limit (off by default): Settings → Sources → "Codex live weekly limit" asks the official `codex app-server` every 15 minutes and on Refresh, so the Codex row's weekly limit also follows Codex Cloud use. The newer of this and the value from Codex's logs is shown. Codex uses its own login; BurnDot reads none of its files (#235).
- Windows: a Details window with your usage over the last 7, 30 or 90 days, in cost or tokens: the total against the same number of days before, and a daily chart stacked by source. The card's footer button is Details again and opens it; source status stays on Settings → Sources. Everything is worked out from the logs already read; nothing is sent anywhere (#244).
- Windows: the Details window also lists your models and project folders (by folder name only, never the full path), splits the cost into input, output and cache with the cache hit rate and an estimate of what cache reads saved, and, for each weekly limit, says where it ends up at the average pace so far (#245).

## 0.6.1 - 2026-12-05

Bug fixes.

Fixed:

- Windows: the tip for the chart bar under the mouse no longer hides the chart's "14-day estimated cost" title. It sits on the same line, at the right end (#180).
- Report a problem no longer keeps the words after a space in a folder name when a file system error names a folder the scan did not list: the folder moves out of the message into the scrubbed path (#225).
- Report a problem no longer keeps part of a folder name when an error message quotes a scanned folder followed by `:` or a closing bracket, as file system errors do (#218).

## 0.6.0 - 2026-12-04

A new look for the ball and the card, skins (with a built-in Pixel skin and your own skin files), a rebuilt Settings window, and Google Antigravity as a new source.

Changes that may surprise you after 0.5.1 (allowed in a `0.y` minor release, see CONTRIBUTING.md):

- Windows: the Details window is gone. Its information is on Settings → Sources, and the card's Details button is now Sources. The raw diagnostic text stays in `burndot-cli --diagnose` and Report a problem.
- Windows: the card no longer has a cost-mode switch. Settings → Pricing has "Always recalculate cost from the price table" instead (off: Auto). A "Logged only" (display) mode saved by 0.5.1 shows as off and works as Auto in the window; `burndot-cli` keeps all three modes.
- Windows: the card no longer closes when you click elsewhere, switch windows or drag the ball. Close it with the ball, Esc, its close button or the tray icon.
- Windows: Settings has no Apply button; every change applies and saves at once.
- Windows: a `settings.json` saved by 0.5.1 keeps its ball sources, so Antigravity is not on the ball until you turn it on in Settings.

Added:

- Google Antigravity (the app, the IDE and the `agy` CLI) is a new source. BurnDot reads each conversation's plain-text transcript under `~/.gemini/antigravity*` (`ANTIGRAVITY_DATA_DIR` or `--antigravity` to choose another folder) and prices it with the Gemini rows now in the price snapshot; Claude models that Antigravity names with a thinking level (for example `claude-opus-5-5-medium`) are priced as the base model. It never opens Antigravity's sign-in file, its conversation databases or anything else in that folder.
- Windows: skins. Settings → Ball & appearance shows each skin as a tile with a small preview of the ball and a piece of the card; a click (or the arrow keys) applies it at once. BITE is the default. Pixel is a warm paper-and-ink skin drawn as pixel art: the ball and the card are drawn on whole screen pixels in cells of 2 DIPs, without smoothing, with notched corners, a hard shadow, pixel icons and chevrons, and pixel letters (BurnDot's own 5x7 and 5x9 glyphs for Latin text and digits, the SimSun bitmaps that come with Windows for Chinese). A text with a character neither has is drawn whole in the system font; nothing is dropped. The choice is saved in `settings.json` as `"skin"`; a file without it, or with an unknown skin, uses BITE.
- Windows: your own skins. A `skin.json` in `<data folder>/skins/<name>/` (colours, three sizes and a pixel mark; data only) gets its own tile and is saved as `"skin": "local:<name>"`. BurnDot does not follow links or junctions there, refuses files over 32 KiB and never writes into `skins`. A skin that does not load or fails a contrast check shows BITE, and its tile says why. The last tile opens the skins folder. The format, `skinFormat` 1, is in `docs/skins.md`, with the Pixel skin as an example file. High contrast overrides every skin, and the program and tray icons stay BITE.
- Windows: a Theme setting: Follow system (the default), Dark or Light, saved as `"theme"` in `settings.json`. With Dark or Light, a change of the Windows app mode is ignored.
- Windows: on the today cost and today tokens faces, a small arrow after the ball's caption says whether today so far is above, near or below your usual by this time of day (the median over the days with usage in the previous 14 days, shown with at least 5 such days). The tooltip and screen readers say it in words.
- Windows: drag the empty part of the card's header to move the ball and the card together. Dragging the ball moves the open card with it and keeps it beside the ball.

Changed:

- Windows: a new look. Near-neutral greys with one burnt-orange accent, in a light and a dark version that follow the Windows app mode; high contrast still uses the system colours. The application and tray icon is a flat burnt-orange dot with one round bite out of it, drawn by hand at 16 and 24 px.
- Windows: the ball is redrawn: a plain face with a thin outline and the bitten-dot mark. The cost reads `≈$2.86`, since every cost is an estimate. A failed scan shows `!`, no logs shows `–`, and a scan shows its percent with a thin progress arc. A ball tucked at a screen edge shows only the mark (or `!`, `–` or the percent) in its visible half. In the light theme the outline is mid grey, so the ball shows on a white desktop.
- Windows: the ball fades after 4 s without the mouse on it and comes back at once when you point at it, or while the card or a menu is open. Settings → "Idle opacity" (was "Opacity when hidden") sets how faint, 40 to 100 % (100 % never fades); the default is 70 %, and a value you chose before carries over. A ball docked at a screen edge tucks away after 0.8 s instead of 2 s. A new failure or Attention sign keeps the ball opaque for 5 s.
- Windows: the Attention sign (an unpriced model, or a log only partly read) is a small filled dot in the warning colour instead of a hollow ring, and the ball's tooltip and screen-reader name start with the reason, for example "Estimate incomplete: 1 model has no price".
- Windows: the card is laid out again: plain text period tabs, a "Token share" bar, each source's percent of the tokens, an "Inactive (N)" row that folds the sources without usage, and notices on a raised strip. It keeps one height across Today, Week and Month (the tallest of the three, at most 560 DIPs); opening a source row scrolls the rows instead of stretching the card. An open source row says whether its cost was logged by the agent, estimated from the price table, or both.
- Windows: Settings is rebuilt. It no longer blocks the ball and the card, opens beside them and remembers where you move it until BurnDot quits. Its settings are on five pages (General, Ball & appearance, Sources, Pricing, About) drawn in the current skin. Every change applies at once; the time zone applies when you press Enter or leave the box, and a new data folder after you confirm it. The mouse wheel only scrolls, and scrolling no longer smears the window. Only changes to what the numbers mean (cost mode, time zone, week start, language, holidays, data folder) rescan the logs.
- Windows: Settings → Pricing shows the price table in use with its date and "Update prices...", one advanced switch for the cost mode, and a group per vendor: DeepSeek with "Use Chinese holiday calendar" and the years it covers (with a warning once today is past them), and any vendor with models that have no price.
- Windows: Settings → Sources shows each source's state in one word (OK, No logs found, Folder not found, Partly read, Failed) with its file count, latest usage and last successful scan, and a Rescan button. Open a source to see its rows, tokens and the folders searched, with your home folder hidden.
- Windows: Report a problem shows, read-only, exactly the text that Copy and "Save as file..." put out, under "Paths and names are removed. Nothing is sent; you copy it yourself." "Open GitHub" opens a blank new-issue page; the report is no longer put into the link. It opens from the tray menu, Settings → About and a "Scan failed" notice on the card.
- Windows: a drag of the ball or the card starts after the system drag distance instead of a fixed 4 pixels.

Fixed:

- Codex: a rollout log larger than 512 MB (plain, or a `.jsonl.zst` that decompresses past 512 MB) was skipped, so its usage was not counted and its forks counted the copied parent history twice. Codex logs are now read as a stream, at any size; a single line longer than 64 MB is skipped with a warning.
- Privacy: the problem report kept some folder names (those under a Windows home folder, such as a project folder in a log path, and names in Chinese, starting with `-` or `(`, or holding a space). Known paths are now written as `<home>\<path>` or `<path>`, keeping only a file's extension, including where a warning's message quotes them. A home folder spelled with other letter case or slashes is now also replaced with `<home>`, and a user name with non-ASCII letters (for example a Chinese account name) with `<user>`.
- Privacy, Windows: the Details window showed, and its Copy button copied, the diagnostics with the home folder and log paths in full, so pasting it into a public issue leaked the Windows user name. That window is gone, and Settings → Sources hides the home folder.
- Windows: `burndot.exe` and `burndot-cli.exe` load system DLLs only from System32, so a DLL placed next to the programs (for example in Downloads) can no longer be loaded in their place.
- `settings.json`, `burndot-home.txt` and `usage-cache.json` are written to a temporary file and renamed into place, so a crash or power loss while saving can no longer leave a truncated file.
- A log that could not be read on one scan (held open by another program, or over the size limit) was cached as read with no rows and never retried, and later growth of a Claude or Grok log was counted only from then on. Such a log is now read again on the next scan. Existing caches are rebuilt once.
- A plain `.jsonl` log larger than 512 MB (other than Codex) is skipped with a warning instead of being read whole into memory.
- Windows: starting `burndot.exe` again while it already runs from the same folder opened a second ball and tray icon on the same data folder. The second start now opens the running copy's card and quits. Copies in different folders still run side by side.
- Windows: quitting during a scan no longer waits for the whole scan; the scan stops before its next log file.
- Windows: closing Settings while prices are downloading no longer freezes the window, and a download whose server name cannot be resolved fails after about 15 seconds instead of waiting forever. "Update prices" saves `prices.json` only to the data folder in use, not to a folder you have browsed to but not applied.
- Windows, several monitors: the ball no longer docks on an edge shared with another monitor, where its hidden half showed on the other screen. A ball saved on a shared edge comes back undocked, and "Reset position" uses the left edge when the right one is shared.
- Windows: the docked ball no longer slides half out of view while its menu or Settings is open, and pointing at it while it slides away brings it back out.
- Windows: the ball's tooltip, tray tip and screen-reader name said "est." after every value, also after a token count, which is not an estimate. Costs now read `≈` once, and token counts have no estimate mark.
- Windows: switching high contrast on or off now repaints the ball, the card and BurnDot's open windows at once.
- Windows: screen readers named every card notice "{n} logs were only partly read". Each notice is now named with its own text, count filled in.
- Windows: notices and the source list use the singular for a count of one ("1 model has no price", "1 log was skipped", "1 file").
- Windows: Settings, Report a problem and the custom date range dialog showed the default Windows icon instead of BurnDot's.
- Windows: the card's "No usage in this period." line no longer sits squeezed against the first source row.
- `burndot-cli --help` and the README now say that `BURNDOT_DATA_DIR` applies to `burndot-cli` only; `burndot.exe` uses the data folder chosen in Settings.

## 0.5.1 - 2026-12-02

First public release.

Fixed:

- Claude Code projects whose folder name contained a word such as `cookie`, `credential`, or `password` were silently left out of the totals. The credential-name filter now looks at the file name only, and a skipped log is counted and reported.
- Windows: logs that an agent still had open for writing could fail with "Could not open file". Logs are now opened with shared read/write access.
- Windows: folders and file names with non-ASCII characters (for example Chinese) could stop the usage cache from being written or make the scan fail, and the same characters in `--data-dir`, `--claude`, and the other path options or environment variables were misread. Paths are now UTF-8 throughout.
- Windows: a log whose full path is longer than 260 characters was refused as "not a regular file" and left out of the totals. Long paths are now read.
- Windows: `--diagnose` wrote doubled carriage returns (CR CR LF) when its output was redirected. It now writes plain CRLF.
- Codex: usage copied into a new rollout was counted again. Sub-agent rollouts that start from a compacted history repeat the last usage of the thread they came from before their first task, and forks of a parent that had compacted copied rows from the middle of the parent's history, which the fork check did not match. Both copies are now left out. The "copied history could not be aligned" warning is shown only when a fork still shares rows with its parent; sub-agents that copied no usage are no longer flagged. Existing caches are rebuilt.
- MSVC builds on systems with a non-UTF-8 code page could mis-compile the Chinese UI strings; all targets are now compiled with `/utf-8`.
- Totals across sources and periods could overflow on corrupt logs with token counts near the 64-bit limit; they now stop at the limit instead of wrapping.
- Linux: the build failed with libcurl older than 7.85 (for example Ubuntu 22.04).

Changed:

- The executables and the tray have an application icon.
- The project is named BurnDot (it was LocalUsage during development, a name another project already uses). The programs are `burndot.exe` and `burndot-cli.exe`, the portable data folder is `burndot-data`, the pointer file is `burndot-home.txt`, and the environment variable is `BURNDOT_DATA_DIR`. A data folder made by a development build is not picked up; rename it by hand if you need it. The executables now carry copyright information in their file properties.
- On first launch the window uses Chinese when the Windows display language is Chinese, otherwise English. A saved language choice is kept.
- The Chinese public holiday table (DeepSeek off-peak estimate) now covers 2026 and 2027 and is generated by `scripts/refresh_holidays.py`.
- Release files are named `BurnDot-X.Y.Z-windows-x64.zip`. The Linux price-update request sends the real version in its User-Agent (it was a fixed `0.1.0`). Release zips include `LICENSE` and `THIRD_PARTY_NOTICES.md`.
- The unit tests build on Windows as well. A CI workflow builds and tests on Linux and Windows for release tags and for pull requests from forks.
- The vendored zstd is trimmed to the directories that are built, and the programs link only its decompressor.
- A privacy gate refuses personal data and secrets (real home paths, machine names, e-mail addresses, tokens, keys, logs, run-time files) in the repository: `scripts/check_personal_data.py`, run by `scripts/check_privacy.py`, `ctest`, a pre-commit hook in `.githooks/`, and a `privacy-gate` workflow on every push and pull request.
- Documentation: `README.md` (English) is the canonical document, `AGENTS.md` is the guide for AI coding agents, and the Chinese README is `README_CN.md`. `CONTRIBUTING.md` states the versioning rules (Semantic Versioning) and the release checklist. Added `.clang-format`, `.editorconfig`, `.gitattributes`, and a pull request template; the sources were reformatted once with `clang-format`.

## 0.5.0

- Reworked Windows window layer (Win32 + Direct2D): the card, ball, Details, Settings, and report window were redrawn.
- Settings are grouped into General, Cost, Ball, and Data. The time zone box filters as you type (`shang` finds `Asia/Shanghai`); Enter takes the first match; an unknown name is shown inline and is not saved.
- Update prices runs on a background thread and shows the result in the status line.
- Placement: the saved ball position is matched to the work area that contains it; a missing monitor falls back to the primary one; dialogs rebuild their fonts on a DPI change.
- Keyboard and accessibility: Ctrl+C copies a plain-text summary, the card closes when it loses focus (unless a menu or dialog is open), high-contrast colors, and no animation when the system turns it off. The ball, card controls, and Details rows expose `IAccessible` children. Not tested with a screen reader.
- `--version`, the report header, and the version resource on both executables read the project version.

## 0.4.0

- The card is laid out from the numbers instead of a fixed size; only the clicked source row expands. A segmented control sets Auto, Price table, or Logged only.
- Source rows show a color dot, a localized name, and tags `est.`, `no price`, `partial`. A missing folder or an empty one is shown as such instead of a zero.
- The ball shows two lines (value and today/week/tokens), with a `~` when the included sources use estimated prices, and an amber dot for unpriced models or partly read logs.
- Warnings are classified (skipped, partial, cache, failed, info). `--diagnose` lists models that have no price.

## 0.3.2

- Windows commands moved to `burndot-cli.exe`, a console-subsystem program, so output can be redirected to a file or pipe. `burndot.exe` stays the window.
- `--diagnose` prints progress on stderr, reads an existing cache without writing it, and counts logs that were listed but not opened.

## 0.3.1

- Auto mode no longer keeps a logged cost of exactly $0 when the row has tokens and the model has a price.
- Pi model ids `deepseek-flash`, `deepseek/deepseek-flash`, and `deepseek-v4-pro` use the DeepSeek rows. A vendor prefix is the part after the last slash.
- DeepSeek Harness ranks duplicate records by event kind, and the inherited fork cut is applied first.
- Incremental cache reads are limited to Claude and Grok.
- Token counts that do not fit in 64 bits are rejected instead of wrapping. The ball can also dock at the top edge.

## 0.3.0

- Added Pi and DeepSeek Harness. Sources come from one registry. Named time zones come from an embedded tzdata table.

## 0.2.x and 0.1.0

- Initial Claude Code, Codex, and Grok Build readers, offline price snapshot, JSON report (`schemaVersion` 1), and the Windows floating ball.
