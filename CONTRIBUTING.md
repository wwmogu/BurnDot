# Contributing to BurnDot

Thanks for helping. BurnDot is a small C++20 program; please keep changes focused.

## Ground rules

- **The product promises bind every change.** No telemetry or background network, nothing written outside the chosen data folder, logs read-only, costs are estimates, no real data in the repository, and the JSON output is a contract. [AGENTS.md](AGENTS.md#product-promises) states each one with the check that holds it. Tests use synthetic fixtures only (`alice`, `acme`, `/home/alice`), and screenshots must not show your real numbers.
- **Dependencies are vendored and few** (yyjson, zstd, SQLite). Adding one needs a license that is compatible with MIT, an entry in `THIRD_PARTY_NOTICES.md` with the full license text, and a reason it is needed. Do not edit `third_party/` or hand-edit `data/tzdata.bin`.

## Documentation and language

| File | Audience | Language |
| --- | --- | --- |
| `README.md` | Users and contributors. The canonical document. | English |
| `README_CN.md` | Chinese translation of the README. | Chinese |
| `AGENTS.md` | AI coding agents. | English |
| `docs/skins.md` (example: `docs/examples/skins/pixel/skin.json`) | People who make skins. `skinFormat` 1 is a compatibility promise. | English |
| `CONTRIBUTING.md`, `SECURITY.md`, `CHANGELOG.md`, `THIRD_PARTY_NOTICES.md` | Contributors and maintainers. | English |

- Everything else is written in English: code, comments, commit messages, and documents. Do not translate `AGENTS.md`, code comments, or the other documents.
- `README_CN.md` may lag, and English wins on conflict. Update it in the same pull request when you change install steps, privacy statements, known limits, the source table, or the supported holiday years (`scripts/check_repo.py` compares the last two); otherwise say in the description that it still needs updating. A further translation is a new `README_<LANG>.md` plus an entry in the language line at the top of every README.
- If you use an AI assistant, point it at `AGENTS.md`; you remain responsible for the change it produces.
- Text shown by the program is localized through the string table in `src/i18n.cpp` (window-only strings: `ui/ui_strings.hpp`). Every row needs English and Chinese; the unit tests check this. Strings the Settings window or the card shows are also listed in `settings_string_ids()` or `panel_string_ids()`. Chinese text belongs only in those tables and the tests that check them.
- The release zips contain `README.md`, `README_CN.md`, `CHANGELOG.md`, `LICENSE`, and `THIRD_PARTY_NOTICES.md`. Renaming or adding one means updating `scripts/package_windows.ps1`, `scripts/package_windows.sh`, and "Releasing" below.

## Build and test

On Linux (libcurl is required for the CLI and `burndot_net_tests`):

```sh
sudo apt install build-essential cmake ninja-build python3 libcurl4-openssl-dev
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build
ctest --test-dir build --output-on-failure
```

`ctest` runs `burndot_tests`, `burndot_net_tests`, the CLI golden comparison, and the check scripts (privacy, layers, repository consistency, `ui/` colours) with their own tests. Keep the build free of warnings (`-Wall -Wextra -Wpedantic`, `/W4` on MSVC).

- **Without libcurl:** add `-DBURNDOT_WITH_NET=OFF`. It does not build `burndot_net`, the programs, `burndot_net_tests`, or `burndot_golden_cli` (so `cli_golden` is absent), and `tests/test_cli.cpp` joins `burndot_tests` only when the CLI is built.
- **Sanitizers** (GCC or Clang; UBSan errors are fatal): `cmake -S . -B build-sanitize -G Ninja -DBURNDOT_SANITIZE=ON`, then build and `ctest` as above.
- **Windows:** build with MSVC (see `README.md`) and run `ctest --test-dir build -C Release --output-on-failure`. Windows-only code in `ui/` has no automated tests; describe how you checked your change by hand.
- **CLI golden output:** `cli_golden` compares JSON, text and diagnostic output from a synthetic home, including stderr. For an intentional change run `python3 tests/check_cli_golden.py build/burndot_golden_cli --update` (Windows: `python tests/check_cli_golden.py build/Release/burndot_golden_cli.exe --update`), review the diff in `tests/golden/`, and rerun the comparison.
- **Layers:** `burndot_core` (pure logic, no OS headers) <- `burndot_platform` <- `burndot_net` <- the programs. `scripts/check_layers.py` holds the include rules and the list of files that may use OS headers.

CI runs the same build and tests on Linux and Windows for pull requests from forks and for release tags.

## Privacy gate

`scripts/check_personal_data.py` refuses personal data and secrets: home folders with a real user name
(`C:\Users\<name>`, `/home/<name>`, `/Users/<name>`), default Windows computer names, e-mail addresses,
API keys and tokens, private keys, agent logs (`*.jsonl`, `*.jsonl.zst`), BurnDot run-time files, `.env` and
key files, and files over 1 MB outside `data/` and `third_party/`. It prints the file, line, and rule, never the
matched text. Use placeholders such as `alice`, `acme`, and `/home/alice` instead. It runs in three places:

1. **Before each commit.** Enable the hook once per clone:

   ```sh
   git config core.hooksPath .githooks
   ```

   `.githooks/pre-commit` checks the commit e-mail (below), scans the staged files, and stops the commit on a
   finding.
2. **With the tests.** `python3 scripts/check_privacy.py` runs it together with the network scan and a check
   that git records `.githooks/pre-commit` as executable, and `ctest` runs that script as the `privacy` test.
3. **On GitHub.** The `privacy-gate` workflow runs it, and the Python tests of the check scripts, on every
   push and pull request. The maintainers
   make it a required check for `main`, so a pull request that fails it cannot be merged.

Commit metadata is public too: every commit's author and committer e-mail is published when it is
pushed. `scripts/check_commit_emails.py` accepts only GitHub's private address
(`<id>+<login>@users.noreply.github.com`, see <https://github.com/settings/emails>) and `noreply@` /
`no-reply@` addresses of bots and AI tools. The pre-commit hook checks the identity the next commit will
use (`--identity`), and the `privacy-gate` workflow checks every commit a push or pull request adds
(`--range`). Set the address once per clone:

```sh
git config user.email <id>+<login>@users.noreply.github.com
```

A commit that already has a personal address must be rewritten before it is pushed, for example
`git commit --amend --reset-author` for the last commit.

To catch your own names too, list them, one per line, in a file named `.privacy-denylist` in the repository
root (for example your account name, computer name, or company). The file is ignored by git, and the scan
refuses to run if it is ever committed. The scan also looks for the account and computer name of the machine
it runs on when they are four characters or longer.

## Contribution workflow

Everyone follows the same workflow: outside contributors, the maintainer, and AI coding agents. It keeps
every change small enough to review, easy to revert, and traceable to the reason it was made.

### The rules

1. **Every change starts from an issue.** Bugs use the bug report template, new behavior the feature
   request template, and everything else (documentation, CI, refactoring, tooling) the maintenance task
   template. If no issue fits, open one first. A typo fix needs an issue too; it can be one line long.
2. **One issue, one branch, one pull request.** Name the branch `<type>/<issue>-<short-name>`, for example
   `fix/9-price-update-folder` or `docs/11-contribution-workflow`. Types: `fix`, `feat`, `refactor`,
   `docs`, `test`, `ci`, `chore`.
3. **One change per pull request.** A pull request fixes one bug, adds one feature, or does one
   refactor. Do not mix in drive-by fixes, renames, reformatting of untouched code, or unrelated cleanups.
   If you notice another problem while working, open a new issue for it and keep going.
4. **Link the issue.** The pull request description contains a closing keyword for its issue, for
   example `Fixes #9` or `Closes #11`. The `pr-policy` check fails without one. Use a closing keyword only
   for the issue this pull request closes: GitHub closes every issue named that way when it merges, so
   mention other issues as plain `#N` or "see #N".
5. **An issue that needs several pull requests is split first.** Such an issue is a parent issue. Before
   anyone starts on it, create one sub-issue per step (GitHub sub-issues, under the parent) so that
   every pull request still has exactly one issue to close. The pull request then says
   `Fixes #<sub-issue>` and, on its own line, `Part of #<parent>`. Never put a closing keyword in front
   of the parent: it would close while steps are still open. The `pr-policy` check fails a pull request
   whose closing keyword names an issue with open sub-issues. Close the parent by hand when its last
   sub-issue is closed.
6. **Squash merge.** Each pull request becomes one commit on `main`, titled
   `<type>: <summary> (#<pull request>)`. Do not push directly to `main`.

The repository owner follows this too: branch protection on `main` applies to administrators, so every
change, including the owner's, lands through a pull request. Squash merging lets the branch hold
work-in-progress commits while `main` keeps one clean commit per change.

### Window changes need screenshots

BurnDot is mostly a window, and `ui/` has no automated tests, so pictures are the evidence:

- A bug report about the window (ball, card, Settings, tray icon) includes a screenshot of the problem.
- A pull request that changes what the window looks like or does includes before and after screenshots.

On Windows, the build also makes `burndot_card_shots`, which draws the card and the ball from fixed
synthetic numbers (many rows, no usage in the period, empty, loading, failed; English and Chinese;
100% and 150% scale, and a few scenes also at 125%, 175% and 200%; dark and light palette) into PNG
files in `build/card-shots/`
(`ctest --test-dir build -C Release -R card_shots`). Run it on `main` and on your branch for before
and after pictures of the card and the ball. They contain no real data, so they need no cropping.
Settings, menus and other windows still need real screenshots.

Screenshots are public. Crop or cover your user name, folder paths, and real usage numbers you do not
want to share; the privacy gate cannot scan images.

### Merging is not releasing

A merge to `main` does not publish anything. Releases are cut by the maintainer when `main` is stable
enough, by the steps in "Releasing (maintainers)" below, and several merged pull requests usually go
into one release.

### When one change is not possible

Sometimes two changes cannot be separated: a refactor that a fix depends on, or two bugs with one root
cause. Then either split it into a chain of pull requests (the refactor first, the fix second, each with
its own issue), or, if even that cannot work, keep them together, link every issue (`Fixes #5, fixes #6`),
and explain under "Why this is not a single change" in the pull request template. "It was quicker" is
not a reason.

### Size guide

A pull request that changes more than about 400 lines (not counting tests, generated data, or vendored
code) is probably doing more than one thing. Check whether it can be split before asking for review.

### Before you open the pull request

- Add or update a test for parser, pricing, or time behavior.
- Only maintainers change the version (see "Releasing (maintainers)" below for the versioning rules).
- Match the style of the file you change. `.clang-format` (Google style, 4-space indent, 120 columns) is not enforced: many files differ from it today, so do not reformat code your change does not touch. `.editorconfig` covers the rest. Follow the [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines) where the existing code does not already settle a question.
- If the change is visible to users, add a line under "Unreleased" in `CHANGELOG.md`.
- Be honest in the description about what you did and did not test.

### Checks on every pull request

| Check | What it does | Required for `main` |
| --- | --- | --- |
| `privacy-gate` | Personal data and network scan (see "Privacy gate" above). | Yes |
| `pr-policy` | The description links an open issue of this repository with a closing keyword, and that issue has no open sub-issues. | Yes |
| CI (`linux`, `windows`) | Build and tests. Runs for pull requests from forks and for release tags. | No |

### AI coding agents

AI agents follow the same rules, plus the extra ones in [AGENTS.md](AGENTS.md#rules-no-check-can-hold).
The person who asked the agent for the change is responsible for it and reviews it before merging.

### AI attribution

If an AI tool wrote part of a commit, end the commit message with one trailer per tool:

```text
Co-Authored-By: <Tool name> <the tool's no-reply address>
```

For example `Co-Authored-By: Claude <noreply@anthropic.com>`. Use the tool's plain name: no model
version, no session or chat links, and no promotional lines. The trailer records that a tool helped; the
person who opens the pull request is still the author and is responsible for the change. When squash
merging, keep these trailers in the merge commit message and drop everything else except the summary
and the issue link.

## Reporting bugs

Use the bug report issue template. On Windows, open Report a problem (tray menu, Settings → About, or a "Scan failed" notice on the card): it removes your home directory, other full paths, and the account name, and shows the exact text before you copy or save it. `burndot-cli --diagnose` does not remove anything: it prints your home directory and every searched folder as they are. If you use it, replace the paths by hand, or paste only the counts and error text. Read whatever you paste before posting. Do not attach raw logs.

## Releasing (maintainers)

This is the checklist for a maintainer.

### Versioning

BurnDot follows [Semantic Versioning 2.0.0](https://semver.org/): `MAJOR.MINOR.PATCH`.

- **PATCH** (`0.5.0` to `0.5.1`): bug fixes only. One release adds one, however many bugs it fixes.
- **MINOR** (`0.5.1` to `0.6.0`): new features that keep existing behavior working (a new log source, a new option, a new JSON field).
- **MAJOR**: a breaking change (a removed or renamed command-line option, a `schemaVersion` bump in the JSON output, a `settings.json` an older version cannot read).
- While the version is `0.y.z` the project is still settling: a minor release may also contain small breaking changes, and the changelog must say so.
- Tags are `vX.Y.Z`. Pre-releases use a suffix such as `v0.6.0-rc.1`.

### 1. Set the version

The version is written in two places and they must match:

- `CMakeLists.txt`: `project(burndot VERSION X.Y.Z ...)`. This feeds the Windows version resources and the application manifest (`ui/app.manifest.in`) of the executables.
- `include/burndot/version.hpp`: `kVersion = "X.Y.Z"`. This feeds `--version`, the report header, the Linux price-download User-Agent, and the text summary.

`scripts/check_repo.py` (a `ctest` test) fails when the two differ, and `scripts/package_windows.ps1` refuses to package.

Then move the "Unreleased" items in `CHANGELOG.md` under a new `## X.Y.Z` heading with the release date.

The version bump and the changelog move are one pull request like any other change, with its own issue
(for example `chore/<issue>-release-X.Y.Z`). Tag the release only after it is merged.

### 2. Refresh dated data

Each refresh is its own pull request, merged before the release pull request.

- `python3 scripts/refresh_prices.py` if the price snapshot should be newer.
- `python3 scripts/build_tzdata.py` rebuilds `data/tzdata.bin` from the system zoneinfo when the time zone rules changed.
- The DeepSeek rates live in `src/pricing.cpp` and are dated; update the README when they change.
- `python3 scripts/refresh_holidays.py <years>` each autumn, once the State Council has published next year's holiday arrangement (the list of years must be consecutive, for example `2026 2027 2028`). It rebuilds `src/cn_holidays.inc`; update the holiday years in both READMEs.

### 3. Check

- `python3 scripts/check_privacy.py`
- Build and run the tests (`ctest --test-dir build --output-on-failure`) on Linux and on Windows.
- Personal-info scan of the tree before tagging: no real usernames, home paths, machine names, e-mail addresses, session ids, or copied real logs (`grep -rIn` for your own account and machine names).
- Start `burndot.exe` once by hand: the ball appears, the card opens, Settings opens and closes.

### 4. Tag and let CI build

Push the tag `vX.Y.Z` on the merged release commit on `main`. The CI workflow (`.github/workflows/ci.yml`) runs on release tags, on pull requests from forks, and on manual start; it does not run on ordinary pushes. For a tag it builds and tests on Linux and on Windows (MSVC), then uploads `BurnDot-X.Y.Z-windows-x64.zip` and `SHA256SUMS.txt` as a workflow artifact.

To build the same files locally, from a Developer PowerShell for VS 2022 in the repository root:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\package_windows.ps1
```

It writes `dist\BurnDot-X.Y.Z-windows-x64.zip` (both executables, `README.md`, `README_CN.md`, `CHANGELOG.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md`) and `dist\SHA256SUMS.txt`. Pass `-BuildDir` to reuse a build you already made. `scripts/package_windows.sh` does the same for a MinGW cross build on Linux.

Release files are named `<Name>-<version>-<os>-<arch>.<ext>` with the common platform words (`windows`, `linux`, `macos`; `x64`, `arm64`).

### 5. Publish

Create the GitHub release from the tag and attach the zip and `SHA256SUMS.txt`. Do not commit zips or executables to the repository. The release notes include, every time:

- What changed (from `CHANGELOG.md`).
- **The executables are not code-signed.** SmartScreen may warn; verify the SHA256 sums.
- The Visual C++ Redistributable (x64) is required (dynamic MSVC runtime).
- Known issues that still apply.
