#!/usr/bin/env python3
"""Fail if the repository is about to contain personal data or secrets.

This is the privacy gate for every contributor, maintainers included. It scans
the files git would commit (tracked and untracked-but-not-ignored files, or only
the staged files with --staged) and fails on:

  home-path          a home folder with a real-looking user name
                     (C:\\Users\\<name>, /home/<name>, /Users/<name>)
  machine-name       a default Windows computer name (DESKTOP- or LAPTOP- and seven characters)
  email              an e-mail address that is not a placeholder or a noreply address
  secret             credential shapes: API keys, GitHub and Slack tokens, AWS keys,
                     private keys, long bearer tokens
  forbidden-file     run-time files, agent logs, .env files, key files, and files over
                     1 MB outside data/ and third_party/
  local-denylist     a string listed in the local, never committed .privacy-denylist
  local-account      the account or computer name of the machine running the scan

Findings name the file, the line, and the rule. The matched text is not printed,
so the output itself can be pasted into an issue or a CI log.

Standard library only. Run from anywhere:
    python3 scripts/check_personal_data.py            # the whole candidate tree
    python3 scripts/check_personal_data.py --staged   # what `git commit` would record
"""

import os
import pathlib
import re
import socket
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
DENYLIST = ".privacy-denylist"
MAX_BYTES = 1024 * 1024

# Directories whose contents are not scanned for text (vendored code, build output).
SKIP_TEXT_PREFIXES = ("third_party/", "dist/", "out/", ".git/")
SKIP_TEXT_DIR_PATTERN = re.compile(r"^(build[^/]*|cmake-build-[^/]*)/")
# Large files are expected only here.
LARGE_FILE_PREFIXES = ("data/", "third_party/")
# Real agent logs may be committed only below these folders (none today: the tests write
# their synthetic logs at run time).
LOG_FIXTURE_PREFIXES = ()

# Placeholder user names used by the fixtures and the documentation.
PLACEHOLDER_USERS = {
    "alice", "bob", "carol", "acme", "user", "username", "users", "you", "your", "yourname",
    "your-name", "name", "me", "runner", "runneradmin", "example", "public", "default",
    "shared", "all", "test", "tester",
}
GENERIC_ACCOUNT_NAMES = {"ubuntu", "root", "admin", "ec2-user", "vagrant"}
EMAIL_ALLOWED_DOMAINS = ("example.com", "example.org", "example.net", "users.noreply.github.com")
EMAIL_ALLOWED_LOCAL_PARTS = ("noreply", "no-reply")
# License texts of vendored code carry their authors' addresses.
EMAIL_ALLOWED_FILES = {"THIRD_PARTY_NOTICES.md"}
# The project's own public repository URL carries the owner's public account name. It is masked
# before the local deny list is applied, so listing that name there does not fail on the URL.
# Update the repository name here if the repository is renamed.
REPO_URL = re.compile(r"github(?:usercontent)?\.com/[A-Za-z0-9-]+/BurnDot\b", re.I)
LICENSE_COPYRIGHT = re.compile(r"^Copyright \(c\) \d{4}")

HOME_PATH = re.compile(
    r"(?:\b[A-Za-z]:(?:\\{1,2}|/)Users(?:\\{1,2}|/)|(?<![\w.])/(?:home|Users)/)([^\\/\s\"'`<>%$*{}()\[\],;:|]+)"
)
MACHINE_NAME = re.compile(r"\b(?:DESKTOP|LAPTOP)-[A-Z0-9]{7}\b")
EMAIL = re.compile(r"\b([A-Za-z0-9._%+-]+)@([A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,})\b")
SECRETS = (
    ("anthropic key", re.compile(r"\bsk-ant-[A-Za-z0-9_-]{20,}")),
    ("api key (sk-)", re.compile(r"\bsk-[A-Za-z0-9_-]{20,}")),
    ("github token", re.compile(r"\b(?:gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{20,})")),
    ("aws access key", re.compile(r"\b(?:AKIA|ASIA)[0-9A-Z]{16}\b")),
    ("slack token", re.compile(r"\bxox[baprs]-[A-Za-z0-9-]{10,}")),
    ("google api key", re.compile(r"\bAIza[0-9A-Za-z_-]{35}")),
    ("private key", re.compile(r"-----BEGIN (?:[A-Z]+ )*PRIVATE KEY-----")),
    ("bearer token", re.compile(r"\b[Bb]earer\s+[A-Za-z0-9._~+/=-]{30,}")),
)

FORBIDDEN_NAMES = {
    "usage-cache.json": "BurnDot cache",
    "settings.json": "BurnDot settings",
    "burndot-home.txt": "BurnDot data folder pointer",
    "id_rsa": "private key",
    "id_ed25519": "private key",
}
FORBIDDEN_SUFFIXES = {
    ".jsonl": "agent log",
    ".jsonl.zst": "agent log",
    ".pem": "key file",
    ".key": "key file",
    ".pfx": "key file",
    ".p12": "key file",
}


def git(*args, binary=False):
    result = subprocess.run(["git", *args], cwd=ROOT, capture_output=True)
    if result.returncode != 0:
        return None
    return result.stdout if binary else result.stdout.decode("utf-8", "replace")


def in_git_work_tree():
    top = git("rev-parse", "--show-toplevel")
    return top is not None and pathlib.Path(top.strip()).resolve() == ROOT


def candidate_files(staged):
    """Returns (relative path, reader) pairs. A reader returns the file's bytes."""
    if staged:
        out = git("diff", "--cached", "--name-only", "-z", "--diff-filter=ACMR", binary=True)
        names = [n.decode("utf-8", "replace") for n in (out or b"").split(b"\0") if n]
        return [(name, lambda name=name: git("show", ":" + name, binary=True) or b"") for name in names]
    if in_git_work_tree():
        out = git("ls-files", "-z", "--cached", "--others", "--exclude-standard", binary=True)
        names = [n.decode("utf-8", "replace") for n in (out or b"").split(b"\0") if n]
    else:
        names = []
        for dirpath, dirnames, filenames in os.walk(ROOT):
            rel_dir = pathlib.Path(dirpath).relative_to(ROOT).as_posix()
            rel_dir = "" if rel_dir == "." else rel_dir + "/"
            dirnames[:] = [
                d for d in dirnames
                if not (rel_dir + d + "/").startswith(SKIP_TEXT_PREFIXES)
                and not SKIP_TEXT_DIR_PATTERN.match(rel_dir + d + "/")
                and d not in (".vs", ".cache")
            ]
            names += [rel_dir + f for f in filenames]
    names = [n for n in names if n != DENYLIST and (ROOT / n).is_file()]
    return [(name, lambda name=name: (ROOT / name).read_bytes()) for name in names]


def forbidden_reason(rel, size):
    lower = rel.lower()
    base = lower.rsplit("/", 1)[-1]
    if "burndot-data/" in "/" + lower:
        return "BurnDot data folder"
    if base in FORBIDDEN_NAMES:
        return FORBIDDEN_NAMES[base]
    if base == "prices.json" or base.startswith("prices.json."):
        return "downloaded price file"
    if base == ".env" or base.startswith(".env."):
        return "environment file"
    for suffix, reason in FORBIDDEN_SUFFIXES.items():
        if lower.endswith(suffix):
            if reason == "agent log" and LOG_FIXTURE_PREFIXES and lower.startswith(LOG_FIXTURE_PREFIXES):
                continue
            return reason
    if size > MAX_BYTES and not lower.startswith(LARGE_FILE_PREFIXES):
        return "larger than 1 MB"
    return None


def load_denylist():
    path = ROOT / DENYLIST
    if not path.is_file():
        return []
    entries = []
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            entries.append(line.lower())
    return entries


def local_names():
    """The account and computer name of this machine, when they are distinctive enough to search for."""
    if os.environ.get("CI"):
        return []
    names = []
    for value, rule in ((os.environ.get("USERNAME") or os.environ.get("USER"), "local-account"),
                        (os.environ.get("COMPUTERNAME") or socket.gethostname(), "local-machine-name")):
        value = (value or "").strip().lower()
        if (len(value) >= 4 and value not in PLACEHOLDER_USERS and
                (rule != "local-account" or value not in GENERIC_ACCOUNT_NAMES) and value != "localhost"):
            names.append((value, rule))
    return names


def scan_text(rel, text, denylist, machine_names):
    findings = []
    lines = text.splitlines()
    for number, line in enumerate(lines, 1):
        rules = []
        for match in HOME_PATH.finditer(line):
            user = match.group(1).lower()
            if user not in PLACEHOLDER_USERS and not user.startswith("."):
                rules.append("home-path")
                break
        if MACHINE_NAME.search(line):
            rules.append("machine-name")
        if rel not in EMAIL_ALLOWED_FILES:
            for match in EMAIL.finditer(line):
                local, domain = match.group(1).lower(), match.group(2).lower()
                if local in EMAIL_ALLOWED_LOCAL_PARTS or domain.endswith(EMAIL_ALLOWED_DOMAINS):
                    continue
                rules.append("email")
                break
        for name, pattern in SECRETS:
            if pattern.search(line):
                rules.append("secret (" + name + ")")
                break
        masked = REPO_URL.sub("github.com/-/-", line).lower()
        if rel == "LICENSE" and LICENSE_COPYRIGHT.match(line):
            masked = ""
        for index, entry in enumerate(denylist, 1):
            if entry in masked:
                rules.append(f"local-denylist (entry {index})")
        for value, rule in machine_names:
            if re.search(r"(?<![a-z0-9])" + re.escape(value) + r"(?![a-z0-9])", masked):
                rules.append(rule)
        findings += [f"{rel}:{number}: {rule}" for rule in rules]
    return findings


def scan(staged=False):
    """Returns (findings, number of files looked at)."""
    if in_git_work_tree() and git("ls-files", "--error-unmatch", DENYLIST) is not None:
        return [f"{DENYLIST}: forbidden-file (the local deny list is tracked by git; remove it with "
                f"`git rm --cached {DENYLIST}`)"], 0
    denylist = load_denylist()
    machine_names = local_names()
    findings = []
    files = candidate_files(staged)
    for rel, read in files:
        data = read()
        reason = forbidden_reason(rel, len(data))
        if reason:
            findings.append(f"{rel}: forbidden-file ({reason})")
            continue
        if rel.startswith(SKIP_TEXT_PREFIXES) or SKIP_TEXT_DIR_PATTERN.match(rel):
            continue
        if b"\0" in data[:8192]:
            continue
        findings += scan_text(rel, data.decode("utf-8", "replace"), denylist, machine_names)
    return findings, len(files)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    staged = "--staged" in argv
    if staged and not in_git_work_tree():
        print("--staged needs a git work tree")
        return 2
    findings, count = scan(staged)
    if findings:
        print("personal data scan FAILED. Remove the data (or replace it with a placeholder such as alice,")
        print("acme, /home/alice) before committing:")
        print("\n".join("  " + finding for finding in findings))
        return 1
    print(f"personal data scan ok ({count} files)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
