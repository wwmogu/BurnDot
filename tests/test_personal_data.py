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

    def scan_with_machine(self, machine_name):
        environment = {
            "CI": "",
            "USER": "alice",
            "USERNAME": "alice",
            "COMPUTERNAME": machine_name,
        }
        with mock.patch.dict(os.environ, environment), mock.patch.object(
                check_personal_data.socket, "gethostname", return_value=machine_name):
            machine_names = check_personal_data.local_names()
            return check_personal_data.scan_text("fixture.md", f"Machine: {machine_name}", [], machine_names)

    def test_generic_vm_accounts_do_not_fail(self):
        for account_name in ("ubuntu", "root", "admin", "ec2-user", "vagrant"):
            with self.subTest(account_name=account_name):
                self.assertEqual(self.scan_with_account(account_name), [])

    def test_generic_machine_names_are_still_detected(self):
        for machine_name in ("ubuntu", "root", "admin", "ec2-user", "vagrant"):
            with self.subTest(machine_name=machine_name):
                self.assertEqual(
                    self.scan_with_machine(machine_name),
                    ["fixture.md:1: local-machine-name"],
                )

    def test_distinctive_account_still_fails(self):
        self.assertEqual(
            self.scan_with_account("acctprobe"),
            ["fixture.md:1: local-account"],
        )

    def test_generic_and_distinctive_home_paths_are_still_protected(self):
        for account_name in ("ubuntu", "acctprobe"):
            with self.subTest(account_name=account_name):
                findings = check_personal_data.scan_text(
                    "fixture.md", f"Path: /home/{account_name}/project", [], []
                )
                self.assertEqual(findings, ["fixture.md:1: home-path"])


if __name__ == "__main__":
    unittest.main()
