# Changelog

All notable changes are listed here, newest first. Costs are estimates.

## Unreleased

Changed:

- Windows: Settings → Ball & appearance shows the skins as tiles instead of a menu: each has a small live preview of the ball (drawn by the ball's own painter) and a piece of the card in that skin, says whether it is built in or which folder it is from, and applies as soon as you click it or move to it with the arrow keys. The chosen tile has an accent edge and a check. A local skin that does not load shows why in its tile, and if it is the one saved, a line says that BITE is shown instead. The last tile opens the skins folder.
- Windows: the cost-mode menu (`Auto ▾`) is gone from the card. Settings → Pricing now shows the price table in use with its date and "Update prices...", one advanced switch, "Always recalculate cost from the price table" (off: Auto), and a group per vendor: DeepSeek with "Use Chinese holiday calendar" and the years it covers (a warning once today is past them), and any vendor with models that have no price, listed. A "Logged only" (display) mode saved before shows as off and works as Auto in the window; the CLI keeps all three modes. An open source row on the card now says whether its cost was logged by the agent, estimated from the price table, or both.
- Windows: Settings is redesigned. It no longer blocks the ball and the card while open, opens beside them instead of over the card, and remembers where you move it until BurnDot quits. Its settings sit on five pages (General, Ball & appearance, Sources, Pricing, About) with BurnDot's own controls in the current skin. Every change applies and saves at once, so there is no Apply button; the time zone applies when you press Enter or leave the box, and a new data folder after you confirm it. The mouse wheel only scrolls; it no longer changes the setting under the pointer. Scrolling no longer smears the window. Only changes to what the numbers mean (cost mode, time zone, week start, language, holidays, data folder) rescan the logs.
- Windows: Report a problem shows exactly the text that Copy and "Save as file..." put out, read-only, under the line "Paths and names are removed. Nothing is sent; you copy it yourself." "Open GitHub" opens a blank new-issue page; the report is no longer put into the link. It opens from the tray menu, Settings → About and a "Scan failed" notice on the card.
- Windows: the Details window is gone. Settings → Sources shows each source's state in one word (OK, No logs found, Folder not found, Partly read, Failed) with its file count, its latest usage and the last successful scan, and a Rescan button. Open a source to see its rows, tokens and the folders searched, with your home folder hidden. The card's Details button is now Sources and opens that page. The raw diagnostic text stays in `--diagnose` and Report a problem.
- Windows: drag the empty part of the card's header (the pointer turns into a move cursor) to move the ball and the card together; while you drag it this way the card stays on its side of the ball and is placed again when you let go. Dragging the ball moves the open card with it and keeps placing it beside the ball as you go, as before. A drag now starts after the system drag distance instead of a fixed 4 pixels.
- Windows: the card no longer closes when you click elsewhere, switch windows or drag the ball. It stays open until you click the ball again, press Esc, press its close button or use the tray icon.
- Windows: a ball docked at a screen edge now tucks away after 0.8 s instead of 2 s. A ball anywhere on the screen fades after 4 s without the mouse on it, and comes back to full opacity as soon as you point at it, or while the card or a menu is open. Settings → "Idle opacity" (was "Opacity when hidden") sets how faint it gets, 40 to 100 % (100 % never fades); the default is 70 %. A value you chose before carries over. A new failure or Attention sign keeps the ball opaque for 5 s. High contrast keeps it opaque, and with Windows animations off it changes without fading.
- Windows: the card keeps one height when you switch between Today, Week and Month: the tallest of the three, at most 560 DIPs. A shorter period leaves space under its rows, and opening a source row scrolls the rows instead of stretching the card. The card hangs from the ball's top (or stands on its bottom in the lower half of the screen), so the period tabs stay put.
- Windows: the small hollow ring at the ball's upper right, the Attention sign, is now a small filled dot in the warning colour, so it no longer looks like a second logo. The ball's tooltip and its name for screen readers now start with the reason, for example "Estimate incomplete: 1 model has no price" or "Some logs were only partly read".

Added:

- Google Antigravity (the app, the IDE and the `agy` CLI) is a new source. BurnDot reads each conversation's plain-text transcript under `~/.gemini/antigravity*` (`ANTIGRAVITY_DATA_DIR` or `--antigravity` to choose another folder) and prices it with the Gemini rows now in the price snapshot. It never opens Antigravity's sign-in file, its conversation databases or anything else in that folder. Settings and the ball's source list gain an Antigravity entry; a `settings.json` saved before keeps its ball sources, so turn Antigravity on there if you want it on the ball.

Fixed:

- Windows: the Settings window, Report a problem and the custom date range dialog showed the default Windows icon instead of BurnDot's, in the title bar and on the taskbar. They now use BurnDot's icon at the window's scale.
- The problem report kept some folder names: those under a Windows home folder, such as a project folder in a log path (`<home>\.claude\projects\<project>\...`), and folder names in Chinese, starting with `-` or `(`, or holding a space. The folders searched and the paths of warnings are now written as `<home>\<path>` or `<path>`, keeping only a file's extension, and the same paths quoted in a warning's message are replaced the same way.
- Windows: screen readers named every notice on the card "{n} logs were only partly read", with the number left out, whatever the notice said. Each notice is now named with the text the card shows for it, count filled in, in the UI language.
- Windows: the card's notices and the Settings source list now use the singular for a count of one: "1 model has no price. Its cost shows as $0.", "1 log was skipped", "1 log was only partly read" and "1 file" instead of "1 models have no price", "1 logs ..." and "1 files".
- Windows: for a `skin.json` that starts with a byte order mark, the Settings line for a JSON syntax error, extra text, a comment or a bad number gave a byte position 3 too small. Positions now count from the start of the file, as `docs/skins.md` says.
- Windows: the idle ball did not fade, because it counted as in use while it held the keyboard focus, which it gets at start and whenever it is clicked. Focus no longer keeps it opaque.
- Windows: the Details window showed, and its **Copy** button copied, the diagnostics with the home folder, log folders and warning paths in full, so pasting it into a public issue leaked the Windows user name. It now shows and copies the same scrubbed text as **Report a problem** (`<home>`, `<path>`, `<user>`).
- Codex: a rollout log larger than 512 MB (plain, or a `.jsonl.zst` that decompresses past 512 MB) was skipped, so its usage was not counted, and forks of it could not strip the copied parent history and counted it twice. Codex logs are now read as a stream, a chunk at a time, so they are counted at any size with memory bounded by the longest line; a line longer than 64 MB is skipped with a warning.
- Antigravity: Claude models that Antigravity names with a thinking level (for example `claude-opus-5-5-medium`) had no price and counted as $0. They are now priced as the base model, like Gemini models already were.
- Windows: the card's "No usage in this period." line no longer sits squeezed against the first source row; the card makes room for it.
- Windows, several monitors: the floating ball no longer docks on an edge shared with another monitor, where its "hidden" half showed on the other screen. It docks only on outer edges of the desktop; a ball saved on a shared edge comes back undocked, and "Reset position" uses the left edge when the right one is shared.
- Windows: the floating ball no longer slides half out of view while its right-click menu or the Settings window is open; the hide countdown starts again after they close.
- Windows: moving the pointer onto the floating ball while it slides into its half-hidden spot now slides it back out. Before, it finished hiding and stayed half hidden under the pointer.
- The problem report removed the home folder only when its spelling matched exactly. A home folder written with other letter case or other slashes (for example `c:/users/...` for `C:\Users\...`) is now also replaced with `<home>`.
- The problem report now also replaces a user name with non-ASCII letters (for example a Chinese Windows account name) with `<user>` where it appears on its own, not only inside the home folder path.
- `settings.json`, the data-folder pointer file `burndot-home.txt`, and `usage-cache.json` are now written to a temporary file and renamed into place, so a crash or power loss while saving can no longer leave a truncated file and lose the settings or the data-folder choice.
- A plain `.jsonl` log larger than 512 MB is now skipped with a warning, like a `.jsonl.zst` log that decompresses to more than 512 MB, instead of being read whole into memory.
- A log that could not be read on one scan (for example because another program held it open for a moment, or because it was over the size limit) was stored in the usage cache as read with no rows, so it was never retried, and later growth of a Claude or Grok log was counted only from that point. Such a log is now read again on the next scan. Existing caches are rebuilt once.
- Windows: quitting during a scan no longer waits for the whole scan to finish; the scan stops before its next log file.
- Windows: closing Settings while prices are downloading no longer freezes the window until the download ends, and a download whose server name cannot be resolved now fails after about 15 seconds instead of waiting forever.
- Windows: "Update prices" in Settings saved `prices.json` to a newly browsed data folder even before the change was applied, so the new prices were not used (and with no data folder set, that folder was used for the session even after Cancel). Prices are now saved only to the data folder in use; after browsing to a new folder, Settings asks you to apply it first.
- Windows: `burndot.exe` and `burndot-cli.exe` load system DLLs only from System32, so a DLL placed next to the extracted programs (for example in Downloads) can no longer be loaded in their place.
- `burndot-cli --help` and the README now say that `BURNDOT_DATA_DIR` applies to `burndot-cli` only; `burndot.exe` uses the data folder chosen in Settings.
- Windows: starting `burndot.exe` again while it is already running from the same folder opened a second ball and tray icon that scanned and wrote the same data folder. The second start now opens the running copy's card and quits. Copies in different folders still run side by side.
- Windows: the floating ball's tooltip, tray tip and screen-reader name no longer add "est." after a cost that already reads `≈`, and no longer call a token count an estimate.
- Windows: switching high contrast on or off (or choosing another high contrast theme) now repaints the ball, an open card and BurnDot's open windows at once, instead of at their next repaint.

Changed:

- Windows: new colours for the ball, the card and BurnDot's own dialogs (near-neutral greys with one burnt-orange accent), with a light and a dark version. BurnDot follows the Windows app mode (light or dark) and switches when it changes; high contrast still uses the system colours.
- Windows: Settings has a Theme choice: Follow system (the default), Dark, or Light. It is saved in `settings.json` as `"theme"`; a file without it follows the system. Applying it repaints the ball, the card and open BurnDot windows at once. With Dark or Light, a change of the Windows app mode is ignored; high contrast still uses the system colours.
- New application and tray icon: a flat burnt-orange dot with one round bite out of the upper right, on a transparent background. The 16 and 24 px sizes are drawn by hand so the bite and the round outline stay clear on dark and light taskbars.
- Windows: the floating ball is redrawn: a plain face with a thin outline and the bitten-dot mark on top. In the light theme the outline is a mid grey, so the ball stays visible on a white or light desktop. The cost reads `≈$2.86`, since every cost is an estimate. A failed scan shows `!` with "failed" and no logs shows `–` with "no logs", in place of the green, grey or red ring; a scan shows its percent with a thin progress arc. A ball tucked half out of view at a screen edge shows only the mark (or `!`, `–` or the scan percent) in its visible half instead of cut-off text.
- Windows: the card is laid out again in the same quiet style. The periods are plain text tabs with an underline on the selected one; the cost mode is an `Auto ▾` menu at the right of the total instead of a row of three buttons; a "Token share" bar shows each source's part of the tokens; each source row shows its percent of the tokens (`<1%` for a tiny share) beside its tokens and cost. Sources with no usage in the period are folded into one "Inactive (N)" row that opens to list them. The header shows the BurnDot mark, and "Reading" or "failed" after the updated time while a scan runs or after one fails. Notices are a warning sign and text on a raised strip. The card's height now follows its content, so it no longer keeps empty room for notices.
- Windows: Settings has a Skin choice: BITE (the default) or Pixel, a warm paper-and-ink palette with square corners and a heavier ball outline. It is saved in `settings.json` as `"skin"`; a file without it, or with an unknown skin, uses BITE. Applying it repaints the ball, the card and open BurnDot windows at once. High contrast still uses the system colours with either skin.
- Windows: with the Pixel skin the floating ball is drawn from square cells of 2 DIPs on whole screen pixels, without smoothing: a stepped disc and outline, scan progress as outline cells coloured clockwise from the top, a larger 8x8 pixel mark, and the big value in built-in pixel digits (`≈ $ . % K M B ! – …` included). A long value uses smaller cells or smaller pixel digits; a value that would not fit even then is drawn in the system font, never shortened. The caption is in pixel letters too; the pace arrow and the attention ring are drawn in cells too.
- Windows: with the Pixel skin the card's shapes are drawn on whole screen pixels, without smoothing, on cells of 2 DIPs so that they read as pixel art at normal size: the card has a 2 DIP outline whose corners are cut in two steps and a hard shadow without blur, down and to the right (none in high contrast); the header shows a larger Pixel mark; the `est.` and other chips, the Details and "Show searched folders" buttons, the notices, the chart's day tip and the hover, focus and press outlines have 2 DIP outlines with notched corners; the selected period's underline is 4 DIPs; the token share bar, the 14-day chart columns, the source dots and the scroll bar are square, with lines and gaps of whole pixels. The `›`, `▾` and `▴` chevrons are drawn as chunky pixel steps, and the refresh, settings and close buttons and the notices' warning sign as 7x7 pixel icons about the size of the font icons they replace. Layout and click areas are unchanged. The hover and focus outlines, scroll bars and status chips of the Details and Settings windows are square with Pixel too.
- Windows: with the Pixel skin the card's and the ball's text is drawn in pixel letters on whole screen pixels, without smoothing: Latin letters, digits and signs from BurnDot's own 5x7 and 5x9 glyphs (with a slashed zero, a regular and a bold weight), and Chinese from the bitmaps built into the SimSun font that comes with Windows. Each text size picks its glyphs and cell for the display scale (100% to 200%). A text with a character neither has, or any text when SimSun is missing, is drawn whole in the system font; no character is dropped or replaced. The "More", cost-mode and "Inactive" labels keep two cells of room before their chevrons. The BITE skin, and the Details and Settings windows with either skin, keep the system font.
- Windows: your own skins. A `skin.json` in `<data folder>/skins/<name>/` appears in Settings → Skin (as its name and folder) and is saved in `settings.json` as `"skin": "local:<name>"`. A skin is data only (colours, three sizes, a pixel mark); BurnDot reads it at start, when Settings opens and on Apply, does not follow links or junctions there, refuses files over 32 KiB, and never writes into `skins`. A skin that does not load or fails a contrast check shows BITE, and Settings names the reason and the field in English or Chinese. The format, `skinFormat` 1, is described in `docs/skins.md`; `docs/examples/skins/pixel/skin.json` is the Pixel skin as a file. High contrast still overrides every skin, and the program and tray icons stay BITE.
- Windows: on the today cost and today tokens faces, a small arrow after the ball's caption says whether today so far is above (up), near (level bar) or below (down) your usual by this time of day: the median of the same local time of day over the days with usage in the previous 14 days. It is shown only with at least 5 such days, and the cost face shows none when a model in the comparison has no price. The tooltip and screen readers say it in words.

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
