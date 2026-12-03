import os
import pathlib
import sys
import unittest
from unittest import mock

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import check_personal_data


class LocalAccountTests(unittest.TestCase):
    def scan_with_account(self, account_name):
        environment = {
            "CI": "",
            "USER": account_name,
            "USERNAME": account_name,
            "COMPUTERNAME": "runner",
        }
        with mock.patch.dict(os.environ, environment), mock.patch.object(
                check_personal_data.socket, "gethostname", return_value="runner"):
            account_names = check_personal_data.local_names()
            return check_personal_data.scan_text("fixture.md", f"Account: {account_name}", [], account_names)

    def test_generic_vm_accounts_do_not_fail(self):
        for account_name in ("ubuntu", "root", "admin", "ec2-user", "vagrant"):
            with self.subTest(account_name=account_name):
                self.assertEqual(self.scan_with_account(account_name), [])

    def test_distinctive_account_still_fails(self):
        self.assertEqual(
            self.scan_with_account("acctprobe"),
            ["fixture.md:1: local-account"],
        )


if __name__ == "__main__":
    unittest.main()
