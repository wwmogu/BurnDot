# Contributing to BurnDot

Thanks for helping. BurnDot is a small C++20 program; please keep changes focused.

## Ground rules

- **Privacy is a feature.** No telemetry, no analytics, no network use except the user-requested price download in `src/price_update.cpp`. Changes that add network code, new files written outside the user's chosen data folder, or reading of credential-like files will not be accepted. `scripts/check_privacy.py` enforces part of this as a text scan.
- **Never commit real data.** No real usage logs, no session ids, no account names, no paths from your own machine, no screenshots of your real numbers. Tests use synthetic fixtures only; use names like `alice`, `acme`, and `/home/alice`.
- **Costs are estimates.** Do not describe them as exact. If a price is unknown, flag the model; do not guess.
- **Dependencies are vendored and few** (yyjson, zstd). Adding one needs a license that is compatible with MIT, an entry in `THIRD_PARTY_NOTICES.md` with the full license text, and a reason it is needed.

## Layout

- `include/burndot`, `src/` — portable core: parsers, dedup, prices, time zones, cache, JSON.
- `cli/` — command-line entry.
- `ui/` — Win32 and Direct2D, Windows only.
- `tests/` — unit tests with synthetic logs (no GoogleTest needed).
- `data/` — embedded price table and time zone table. `scripts/` rebuilds them.

## Documentation and language

- Everything is written in English: code, comments, commit messages, and all documents. `README.md` is the canonical document.
- Translated READMEs are separate files named `README_<LANG>.md` (Chinese: `README_CN.md`). They may lag; when you change install steps, privacy statements, or known limits in `README.md`, update the translation in the same pull request or say in the description that it still needs one.
- `AGENTS.md` is the guide for AI coding agents and is English only. If you use an AI assistant, point it at that file; you remain responsible for the change it produces.
- Text shown by the program itself is localized through the string table in `src/i18n.cpp` (English and Chinese). A new user-visible string needs both.

## Build and test

On Linux:

```sh
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build
./build/burndot_tests
```

On Windows build with MSVC (see `README.md`) and run `ctest --test-dir build -C Release --output-on-failure`. Windows-only code in `ui/` has no automated tests; describe how you checked your change by hand.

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

   `.githooks/pre-commit` scans the staged files and stops the commit on a finding.
2. **With the tests.** `python3 scripts/check_privacy.py` runs it together with the network scan, and
   `ctest` runs that script as the `privacy` test.
3. **On GitHub.** The `privacy-gate` workflow runs it on every push and pull request. The maintainers
   make it a required check for `main`, so a pull request that fails it cannot be merged.

To catch your own names too, list them, one per line, in a file named `.privacy-denylist` in the repository
root (for example your account name, computer name, or company). The file is ignored by git, and the scan
refuses to run if it is ever committed. The scan also looks for the account and computer name of the machine
it runs on when they are four characters or longer.

## Pull requests

- One logical change per pull request; explain what and why.
- Add or update a test for parser, pricing, or time behavior.
- Only maintainers change the version (see "Releasing (maintainers)" below for the versioning rules).
- Format C++ with `clang-format` (the repository's `.clang-format` is Google style with 4-space indent and 120 columns); `.editorconfig` covers the rest. Follow the [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines) where the existing code does not already settle a question.
- Warnings are errors you should not introduce (`/W4` on MSVC, `-Wall -Wextra -Wpedantic` elsewhere).
- Be honest in the description about what you did and did not test.

## Reporting bugs

Use the bug report issue template and paste the output of `burndot-cli --diagnose`. It removes your home directory and account name, but please read it before posting. Do not attach raw logs.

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
- `include/burndot/burndot.hpp`: `kVersion = "X.Y.Z"`. This feeds `--version`, the report header, the Linux price-download User-Agent, and the text summary.

`scripts/package_windows.ps1` refuses to package when the two differ.

Then move the "Unreleased" items in `CHANGELOG.md` under a new `## X.Y.Z` heading with the release date.

### 2. Refresh dated data

- `python3 scripts/refresh_prices.py` if the price snapshot should be newer.
- `python3 scripts/refresh_holidays.py <years>` each autumn, once the State Council has published next year's holiday arrangement (the list of years must be consecutive, for example `2026 2027 2028`).

### 3. Check

- `python3 scripts/check_privacy.py`
- Build and run the tests (`ctest --test-dir build --output-on-failure`) on Linux and on Windows.
- Personal-info scan of the tree before tagging: no real usernames, home paths, machine names, e-mail addresses, session ids, or copied real logs (`grep -rIn` for your own account and machine names).
- Start `burndot.exe` once by hand: the ball appears, the card opens, Settings opens and closes.

### 4. Tag and let CI build

Push the tag `vX.Y.Z`. The CI workflow (`.github/workflows/ci.yml`) runs on release tags, on pull requests from forks, and on manual start; it does not run on ordinary pushes. For a tag it builds and tests on Linux and on Windows (MSVC), then uploads `BurnDot-X.Y.Z-windows-x64.zip` and `SHA256SUMS.txt` as a workflow artifact.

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
