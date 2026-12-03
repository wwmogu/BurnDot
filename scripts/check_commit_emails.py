#!/usr/bin/env python3
"""Fail if a commit would publish a personal e-mail address as its author or committer.

The file scan (check_personal_data.py) cannot see commit metadata, but every commit's
author and committer e-mail becomes public once it is pushed. Allowed addresses:

  <id>+<name>@users.noreply.github.com   GitHub's private address (Settings > Emails)
  noreply@<domain>, no-reply@<domain>      bot and AI tool addresses, e.g. noreply@github.com

Findings name the commit and the field, never the address, so the output can be
pasted into an issue or a CI log. Standard library only.

    python3 scripts/check_commit_emails.py --identity          # what the next `git commit` would use
    python3 scripts/check_commit_emails.py --range BASE..HEAD  # commits in a push or pull request
"""

import subprocess
import sys

ALLOWED_DOMAIN_SUFFIX = "users.noreply.github.com"
ALLOWED_LOCAL_PARTS = ("noreply", "no-reply")


def email_allowed(email):
    email = email.strip().strip("<>").lower()
    local, at, domain = email.rpartition("@")
    if not at or not local or not domain:
        return False
    return domain == ALLOWED_DOMAIN_SUFFIX or domain.endswith("." + ALLOWED_DOMAIN_SUFFIX) or local in ALLOWED_LOCAL_PARTS


def git(*args):
    return subprocess.run(("git",) + args, check=True, capture_output=True, text=True).stdout


def ident_email(variable):
    # `git var` prints "Name <email> timestamp zone" and honours GIT_AUTHOR_EMAIL and friends.
    text = git("var", variable)
    start, end = text.find("<"), text.rfind(">")
    return text[start + 1:end] if 0 <= start < end else ""


def check_identity():
    findings = []
    for field, variable in (("author", "GIT_AUTHOR_IDENT"), ("committer", "GIT_COMMITTER_IDENT")):
        if not email_allowed(ident_email(variable)):
            findings.append(f"next commit: {field} e-mail is not a noreply address")
    return findings


def check_range(revisions):
    findings = []
    log = git("log", "--format=%h%x00%ae%x00%ce", *revisions)
    for line in log.splitlines():
        if not line:
            continue
        commit, author, committer = line.split("\0")
        for field, email in (("author", author), ("committer", committer)):
            if not email_allowed(email):
                findings.append(f"commit {commit}: {field} e-mail is not a noreply address")
    return findings


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    try:
        if argv[:1] == ["--identity"] and len(argv) == 1:
            findings = check_identity()
        elif argv[:1] == ["--range"] and len(argv) >= 2:
            findings = check_range(argv[1:])
        else:
            print("usage: check_commit_emails.py --identity | --range <git log revisions>")
            return 2
    except (OSError, subprocess.CalledProcessError) as error:
        print(f"commit e-mail check could not run git: {error.__class__.__name__}")
        return 2
    if findings:
        print("commit e-mail check FAILED. Commits publish their author and committer e-mail.")
        print("Use your GitHub noreply address (github.com/settings/emails), for example:")
        print("  git config user.email <id>+<login>@users.noreply.github.com")
        print("\n".join("  " + finding for finding in findings))
        return 1
    print("commit e-mail check ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
