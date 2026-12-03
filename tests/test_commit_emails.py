import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import check_commit_emails


class EmailRuleTests(unittest.TestCase):
    def test_noreply_addresses_pass(self):
        for email in ("12345+alice@users.noreply.github.com", "alice@users.noreply.github.com",
                      "41898282+github-actions[bot]@users.noreply.github.com", "noreply@github.com",
                      "noreply@anthropic.com", "No-Reply@Example.org", "<noreply@github.com>"):
            with self.subTest(email=email):
                self.assertTrue(check_commit_emails.email_allowed(email))

    def test_personal_addresses_fail(self):
        # Only placeholder domains here: the personal data scan rejects real-looking addresses in the tree.
        for email in ("alice@example.com", "alice@mail.example.net", "noreply.alice@example.org",
                      "alice@users.noreply.github.com.example.com", "alice@noreply.example.com", "", "alice"):
            with self.subTest(email=email):
                self.assertFalse(check_commit_emails.email_allowed(email))


@unittest.skipUnless(shutil.which("git"), "git is not installed")
class GitTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.repo = self.tmp.name
        self.env = {
            "GIT_CONFIG_GLOBAL": os.devnull,
            "GIT_CONFIG_NOSYSTEM": "1",
            "GIT_AUTHOR_NAME": "alice",
            "GIT_COMMITTER_NAME": "alice",
        }
        self.git("init", "-q")

    def tearDown(self):
        self.tmp.cleanup()

    def git(self, *args, author="1+alice@users.noreply.github.com", committer="noreply@github.com"):
        env = dict(os.environ, **self.env, GIT_AUTHOR_EMAIL=author, GIT_COMMITTER_EMAIL=committer)
        return subprocess.run(("git", "-C", self.repo) + args, check=True, capture_output=True, text=True,
                              env=env).stdout.strip()

    def commit(self, **emails):
        self.git("commit", "-q", "--allow-empty", "-m", "change", **emails)
        return self.git("rev-parse", "--short", "HEAD")

    def run_check(self, *args, author="1+alice@users.noreply.github.com", committer="noreply@github.com"):
        env = dict(self.env, GIT_AUTHOR_EMAIL=author, GIT_COMMITTER_EMAIL=committer)
        with mock.patch.dict(os.environ, env):
            cwd = os.getcwd()
            os.chdir(self.repo)
            try:
                return check_commit_emails.main(list(args))
            finally:
                os.chdir(cwd)

    def test_range_reports_only_bad_commits_without_printing_the_address(self):
        base = self.commit()
        good = self.commit()
        bad = self.commit(author="alice@example.com")
        with mock.patch("builtins.print") as printed:
            self.assertEqual(self.run_check("--range", f"{base}..HEAD"), 1)
        output = "\n".join(" ".join(str(part) for part in call.args) for call in printed.call_args_list)
        self.assertIn(f"commit {bad}: author", output)
        self.assertNotIn(good, output)
        self.assertNotIn("example.com", output)
        with mock.patch("builtins.print"):
            self.assertEqual(self.run_check("--range", f"{base}..{good}"), 0)

    def test_identity_uses_the_next_commit_identity(self):
        self.commit()
        with mock.patch("builtins.print"):
            self.assertEqual(self.run_check("--identity"), 0)
            self.assertEqual(self.run_check("--identity", committer="alice@example.com"), 1)


if __name__ == "__main__":
    unittest.main()
