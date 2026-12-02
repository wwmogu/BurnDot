#!/usr/bin/env python3
"""Fail if BurnDot sources grow a telemetry or silent-network path, or if the
repository is about to contain personal data or secrets.

The first part is a text scan of the program we ship. It does not prove the
absence of every possible side effect; the unit tests cover the runtime rules
(no cache without a chosen folder, credential-like names are not opened, price
updates reject an empty folder and plain http). The second part is
scripts/check_personal_data.py; see that file for its rules.
"""

import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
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


def main() -> int:
    failures = []
    scanned = 0
    for path in ROOT.rglob("*"):
        if not path.is_file() or path.suffix not in EXTENSIONS:
            continue
        relative = path.relative_to(ROOT).as_posix()
        if relative.startswith(SKIP):
            continue
        text = path.read_text(encoding="utf-8", errors="replace").lower()
        scanned += 1
        for word in BANNED:
            if word in text:
                failures.append(f"{relative} contains {word}")
        if relative != "src/price_update.cpp":
            for word in NETWORK:
                if word in text:
                    failures.append(f"{relative} contains network API {word}")
    if scanned < 10:
        failures.append(f"only scanned {scanned} files")
    personal, checked = check_personal_data.scan()
    failures += personal
    if failures:
        print("\n".join(failures))
        return 1
    print(f"privacy scan ok ({scanned} source files, {checked} files checked for personal data)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
