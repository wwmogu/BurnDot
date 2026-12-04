#!/usr/bin/env python3
"""Fail when facts that live in two places disagree (#214).

1. The version in CMakeLists.txt project() equals kVersion in include/burndot/version.hpp.
2. README.md and README_CN.md name the same years in their Chinese holiday sentence, and their source
   tables have the same rows: the same number, and the same environment variables in each row.

tests/test_check_repo.py holds examples each rule must fail and pass. Both languages of every string in
the program's string tables are checked by the unit tests (tests/test_report.cpp), not here.
"""

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]

CMAKE_VERSION = re.compile(r"^\s*project\(\s*burndot\s+VERSION\s+([0-9][0-9A-Za-z.+-]*)", re.MULTILINE | re.IGNORECASE)
HEADER_VERSION = re.compile(r'\bkVersion\s*=\s*"([^"]*)"')
# The sentence about the Chinese holiday table, in either language, and the years in it.
HOLIDAY_LINE = re.compile(r"^.*(?:holiday table|节假日表).*$", re.MULTILINE | re.IGNORECASE)
YEAR = re.compile(r"\b(20\d\d)\b|(20\d\d)\s*年")
ENV_VAR = re.compile(r"`([A-Z][A-Z0-9_]{2,})(?=[`/])")


def version_problems(cmake_text, header_text):
    cmake = CMAKE_VERSION.search(cmake_text)
    header = HEADER_VERSION.search(header_text)
    if not cmake:
        return ["CMakeLists.txt: project(burndot VERSION ...) not found"]
    if not header:
        return ["include/burndot/version.hpp: kVersion not found"]
    if cmake[1] != header[1]:
        return [f"version differs: CMakeLists.txt has {cmake[1]}, include/burndot/version.hpp has {header[1]}"]
    return []


def holiday_years(readme_text):
    """The years named in the holiday sentence, or None when the README has no such sentence."""
    line = HOLIDAY_LINE.search(readme_text)
    if not line:
        return None
    return sorted({a or b for a, b in YEAR.findall(line[0])})


def source_table(readme_text):
    """The environment variables of each row of the first table (the sources table), in order."""
    rows = []
    in_table = False
    for line in readme_text.splitlines():
        if line.startswith("|"):
            in_table = True
            cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
            if all(set(cell) <= set("-: ") for cell in cells):
                continue  # the --- line under the header
            rows.append(ENV_VAR.findall(line))
        elif in_table:
            break
    return rows[1:]  # without the header row


def readme_problems(english, chinese):
    problems = []
    years_en, years_cn = holiday_years(english), holiday_years(chinese)
    if years_en is None or years_cn is None:
        problems.append("README.md or README_CN.md: the Chinese holiday table sentence was not found")
    elif years_en != years_cn:
        problems.append(f"holiday years differ: README.md {years_en}, README_CN.md {years_cn}")
    table_en, table_cn = source_table(english), source_table(chinese)
    if not table_en:
        problems.append("README.md: the source table was not found")
    elif len(table_en) != len(table_cn):
        problems.append(f"source table has {len(table_en)} rows in README.md and {len(table_cn)} in README_CN.md")
    else:
        for number, (row_en, row_cn) in enumerate(zip(table_en, table_cn), 1):
            if row_en != row_cn:
                problems.append(f"source table row {number} differs: README.md {row_en}, README_CN.md {row_cn}")
    return problems


def read(name):
    return (ROOT / name).read_text(encoding="utf-8")


def main() -> int:
    problems = version_problems(read("CMakeLists.txt"), read("include/burndot/version.hpp"))
    problems += readme_problems(read("README.md"), read("README_CN.md"))
    if problems:
        print("\n".join(problems))
        return 1
    print("repository consistency ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
