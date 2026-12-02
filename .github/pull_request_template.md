<!--
One pull request = one issue = one change. See "Contribution workflow" in CONTRIBUTING.md.
The pr-policy check fails unless the line below links an open issue of this repository.
-->

Fixes #

<!-- If this is one step of a larger (parent) issue: "Fixes" names the sub-issue for this step, and the
line below names the parent. Never write a closing keyword in front of the parent. Delete the line otherwise.
Part of #
-->

## What changed

<!-- One or two sentences: what this pull request does. -->

## Why this approach

<!-- Where the change sits (see the repository map in AGENTS.md) and why this way rather than the obvious alternative. -->

## Single change

- [ ] This pull request makes one change for one issue, with no unrelated fixes, renames, or reformatting.
- [ ] Other problems I noticed are filed as new issues, not fixed here.

<!-- Only if it is NOT a single change, keep this heading and explain why the changes cannot be split:
## Why this is not a single change
-->

## How it was checked

- [ ] `python3 scripts/check_privacy.py` passes (network and personal data scan; no real paths, names, logs, or keys)
- [ ] Built and ran `burndot_tests` on: <!-- Linux / Windows -->
- [ ] If parsing or cost logic changed: added or updated a test with synthetic data only
- [ ] If the Windows window layer (`ui/`) changed: checked by hand on Windows, with before and after screenshots below
- [ ] If users will notice the change: a line under "Unreleased" in `CHANGELOG.md`

## Screenshots

<!-- Required when the window changes: before and after. Use synthetic or cropped numbers; no real user names or paths. Delete this section otherwise. -->

## Notes for the reviewer

<!-- Anything risky, anything not tested. If an AI agent wrote this, say which parts you reviewed yourself. -->
