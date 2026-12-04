"""Examples that scripts/check_repo.py must fail and must pass (#214)."""

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import check_repo  # noqa: E402

CMAKE = "cmake_minimum_required(VERSION 3.20)\nproject(burndot VERSION 1.2.3 LANGUAGES C CXX)\n"
HEADER = 'inline constexpr const char* kVersion = "1.2.3";\n'

ENGLISH = """Intro.

| Source | Where it reads (defaults) |
| --- | --- |
| Claude Code | `CLAUDE_CONFIG_DIR`, otherwise `~/.claude/projects` |
| Pi | `PI_CODING_AGENT_SESSION_DIR`, `PI_AGENT_DIR/sessions` |

| Flag | Meaning |
| --- | --- |
| `--json` | JSON |

- The Chinese holiday table covers 2026 and 2027.
"""

CHINESE = """简介。

| 来源 | 默认位置 |
| --- | --- |
| Claude Code | `CLAUDE_CONFIG_DIR`，否则 `~/.claude/projects` |
| Pi | `PI_CODING_AGENT_SESSION_DIR`、`PI_AGENT_DIR/sessions` |

- 中国节假日表含 2026 年和 2027 年。
"""


class VersionTests(unittest.TestCase):
    def test_equal_versions_pass(self):
        self.assertEqual(check_repo.version_problems(CMAKE, HEADER), [])

    def test_different_versions_fail(self):
        problems = check_repo.version_problems(CMAKE, HEADER.replace("1.2.3", "1.2.4"))
        self.assertEqual(len(problems), 1)
        self.assertIn("1.2.4", problems[0])

    def test_a_missing_version_fails(self):
        self.assertTrue(check_repo.version_problems("project(burndot LANGUAGES CXX)\n", HEADER))
        self.assertTrue(check_repo.version_problems(CMAKE, "// no version\n"))


class ReadmeTests(unittest.TestCase):
    def test_matching_readmes_pass(self):
        self.assertEqual(check_repo.readme_problems(ENGLISH, CHINESE), [])

    def test_different_holiday_years_fail(self):
        problems = check_repo.readme_problems(ENGLISH, CHINESE.replace("2027 年", "2028 年"))
        self.assertTrue(any("holiday" in p for p in problems), problems)

    def test_a_missing_holiday_sentence_fails(self):
        self.assertTrue(check_repo.readme_problems(ENGLISH, CHINESE.replace("中国节假日表", "表")))

    def test_a_source_row_missing_from_one_readme_fails(self):
        cut = "\n".join(line for line in CHINESE.splitlines() if not line.startswith("| Pi"))
        problems = check_repo.readme_problems(ENGLISH, cut)
        self.assertTrue(any("rows" in p for p in problems), problems)

    def test_a_different_variable_in_a_row_fails(self):
        problems = check_repo.readme_problems(ENGLISH, CHINESE.replace("PI_AGENT_DIR", "PI_DIR"))
        self.assertTrue(any("row 2" in p for p in problems), problems)

    def test_only_the_first_table_is_the_source_table(self):
        self.assertEqual(len(check_repo.source_table(ENGLISH)), 2)


class RepositoryTests(unittest.TestCase):
    def test_the_repository_passes(self):
        self.assertEqual(check_repo.main(), 0)


if __name__ == "__main__":
    unittest.main()
