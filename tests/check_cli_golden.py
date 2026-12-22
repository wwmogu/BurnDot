"""Compare the complete CLI streams against the synthetic report fixtures."""

import argparse
import difflib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile


GOLDEN = Path(__file__).resolve().with_name("golden")


def normalize(data, home, filename):
    data = data.replace(b"\r\n", b"\n")
    root = str(home)
    separator = os.sep
    if filename == "report.json":
        # The CLI escapes backslashes and quotes inside JSON strings.
        root = json.dumps(root, ensure_ascii=False)[1:-1]
        separator = json.dumps(separator)[1:-1]
    prefix = root.encode("utf-8")
    sep = separator.encode("ascii")
    # A folder name may hold single spaces ("Code - Insiders").
    path = re.escape(prefix) + rb"(?:" + re.escape(sep) + rb"[\w.-]+(?: [\w.-]+)*)*"
    data = re.sub(path, lambda m: b"<HOME>" + m[0][len(prefix):].replace(sep, b"/"), data)
    if filename == "diagnose.txt":
        # Preserve the labels, precision requirement and units of the wall-clock timings.
        data = re.sub(rb"^  discover \d+\.\d ms  parse \d+\.\d ms$",
                      b"  discover <time> ms  parse <time> ms", data, flags=re.M)
        data = re.sub(rb"^Total \d+\.\d ms$", b"Total <time> ms", data, flags=re.M)
    return data


def show_diff(name, expected, actual):
    print(f"--- expected/{name}\n+++ actual/{name}")
    if name == "report.json":
        # JSON is emitted on one line. Show the original bytes around the first change.
        offset = next((i for i, (a, b) in enumerate(zip(expected, actual)) if a != b),
                      min(len(expected), len(actual)))
        window = slice(max(0, offset - 45), offset + 45)
        print(f"@@ byte {offset} @@\n- {expected[window]!r}\n+ {actual[window]!r}")
    else:
        left = expected.decode("utf-8", errors="backslashreplace").splitlines(keepends=True)
        right = actual.decode("utf-8", errors="backslashreplace").splitlines(keepends=True)
        for line in list(difflib.unified_diff(left, right, n=2))[2:]:
            print(line, end="" if line.endswith("\n") else "\n\\ No newline at end of file\n")


def check(driver, update):
    with tempfile.TemporaryDirectory(prefix="burndot-golden-") as temp:
        home = Path(temp).resolve() / "alice"
        home.mkdir()
        # The app data folders point inside the synthetic home, so a real Windows profile is never read.
        roaming = home / "AppData" / "Roaming"
        local = home / "AppData" / "Local"
        env = dict(os.environ, USERPROFILE=str(home), HOME=str(home), APPDATA=str(roaming), LOCALAPPDATA=str(local),
                   TZ="UTC", LC_ALL="C")
        for key in ("CLAUDE_CONFIG_DIR", "CODEX_HOME", "GROK_HOME", "DSH_HOME",
                    "PI_CODING_AGENT_SESSION_DIR", "PI_CODING_AGENT_DIR", "PI_AGENT_DIR", "MINIMAX_DATA_DIR", "MAVIS_DATA_DIR", "VIBE_HOME", "FORGE_CONFIG", "ZED_DATA_DIR", "XUM_ROOT", "MUX_ROOT"):
            env.pop(key, None)
        subprocess.run([driver, "--write-fixture"], cwd=home, env=env, check=True)
        # An explicit, empty data directory isolates embedded prices from saved preferences.
        (home / "data").mkdir()
        command = [driver, "--timezone", "UTC", "--language", "en", "--no-cache", "--data-dir", "data"]
        outputs = {}
        for flags, stdout, stderr in [
            (["--json"], "report.json", None),
            ([], "report.txt", "report.stderr.txt"),
            (["--diagnose"], "diagnose.txt", "diagnose.stderr.txt"),
        ]:
            result = subprocess.run(command + flags, cwd=home, env=env, capture_output=True)
            if result.returncode:
                raise RuntimeError(f"{stdout}: exit {result.returncode}\n{result.stderr.decode('utf-8')}")
            outputs[stdout] = normalize(result.stdout, home, stdout)
            if stderr:
                outputs[stderr] = normalize(result.stderr, home, stderr)
            elif result.stderr:
                show_diff("JSON stderr", b"", result.stderr)
                return False

    if update:
        GOLDEN.mkdir(exist_ok=True)
        for name, data in outputs.items():
            (GOLDEN / name).write_bytes(data)
        return True
    passed = True
    for name, actual in outputs.items():
        expected = (GOLDEN / name).read_bytes()
        if expected != actual:
            show_diff(name, expected, actual)
            passed = False
    return passed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", type=Path)
    parser.add_argument("--update", action="store_true", help="rewrite the expected files")
    args = parser.parse_args()
    raise SystemExit(0 if check(args.driver.resolve(), args.update) else 1)
