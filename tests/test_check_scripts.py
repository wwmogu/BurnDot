"""Examples that the check scripts must fail and must pass (#213): every rule of scripts/check_layers.py,
the pre-commit hook mode and process launch checks in scripts/check_privacy.py, and the path normalizing
of tests/check_cli_golden.py."""

import contextlib
import io
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import check_layers  # noqa: E402
import check_privacy  # noqa: E402

sys.path.insert(0, str(ROOT / "tests"))
import check_cli_golden  # noqa: E402

# A tiny tree that passes every layer rule. Each test changes or adds one file.
BASE = {
    "include/burndot/core.hpp": "#pragma once\n#include <string>\n",
    "src/core.cpp": '#include "burndot/core.hpp"\n#include <vector>\n',
    "src/files.cpp": "#include <windows.h>\n#include <unistd.h>\n",
    "ui/app.hpp": "#pragma once\n",
    "ui/app.cpp": '#include "ui/app.hpp"\n#include "burndot/core.hpp"\n#include <windows.h>\n#include <d2d1.h>\n',
    "cli/cli.hpp": "#pragma once\n",
    "CMakeLists.txt": "set(CORE_SOURCES\n  src/core.cpp\n)\n",
}


def run_layers(changes):
    with tempfile.TemporaryDirectory() as directory:
        root = pathlib.Path(directory)
        for name, text in {**BASE, **changes}.items():
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text(text, encoding="utf-8")
        out = io.StringIO()
        with mock.patch.object(check_layers, "ROOT", root), contextlib.redirect_stdout(out):
            code = check_layers.main()
        return code, out.getvalue()


class LayerRuleTests(unittest.TestCase):
    def assert_fails(self, changes, rule):
        code, out = run_layers(changes)
        self.assertEqual(code, 1, out)
        self.assertIn(rule, out)

    def assert_passes(self, changes):
        code, out = run_layers(changes)
        self.assertEqual(code, 0, out)

    def test_the_base_tree_passes(self):
        self.assert_passes({})

    def test_rule_1_core_must_not_include_ui_or_cli(self):
        self.assert_fails({"src/core.cpp": '#include "ui/app.hpp"\n'}, "rule 1")
        self.assert_fails({"src/core.cpp": '#include "../cli/cli.hpp"\n'}, "rule 1")
        self.assert_fails({"include/burndot/core.hpp": '#include "ui/app.hpp"\n'}, "rule 1")
        self.assert_passes({"src/core.cpp": '#include "burndot/core.hpp"\n'})

    def test_rule_2_only_listed_platform_files_include_os_headers(self):
        self.assert_fails({"src/core.cpp": "#include <windows.h>\n"}, "rule 2")
        self.assert_fails({"src/core.cpp": "#include <sys/stat.h>\n"}, "rule 2")
        self.assert_fails({"src/core.cpp": "#include <some/unknown.h>\n"}, "rule 2")
        self.assert_passes({"src/core.cpp": "#include <vector>\n#include <cstdio>\n"})
        self.assert_passes({"src/files.cpp": "#include <windows.h>\n"})

    def test_rule_3_public_headers_include_no_os_headers(self):
        self.assert_fails({"include/burndot/core.hpp": "#include <unistd.h>\n"}, "rule 3")
        self.assert_passes({"include/burndot/core.hpp": "#include <string_view>\n"})

    def test_rule_4_ui_includes_only_ui_and_public_headers(self):
        self.assert_fails({"ui/app.cpp": '#include "cli/cli.hpp"\n'}, "rule 4")
        self.assert_fails({"ui/app.cpp": '#include "../src/files.cpp"\n'}, "rule 4")
        self.assert_passes({"ui/app.cpp": '#include "app.hpp"\n#include "burndot/core.hpp"\n#include <windows.h>\n'})

    def test_rule_5_core_does_not_build_platform_files(self):
        self.assert_fails({"CMakeLists.txt": "set(CORE_SOURCES\n  src/core.cpp\n  src/files.cpp\n)\n"}, "rule 5")
        self.assert_fails({"CMakeLists.txt": "add_library(x)\n"}, "rule 5")

    def test_comments_and_strings_are_not_includes(self):
        self.assert_passes({"src/core.cpp": '// #include "ui/app.hpp"\nconst char* s = "#include <windows.h>";\n'})
        self.assert_passes({"src/core.cpp": '/*\n#include "ui/app.hpp"\n*/\n'})


class BannedWordTests(unittest.TestCase):
    def test_the_roaming_file_may_name_its_variable_once(self):
        self.assertEqual(check_privacy.banned_words("src/roaming.cpp", 'get("appdata");'), [])
        self.assertEqual(check_privacy.banned_words("src/roaming.cpp", 'get("appdata"); get("localappdata");'), [])

    def test_any_other_use_of_the_roaming_folder_fails(self):
        # Twice in the allowed file, outside quotes there, or anywhere in another file.
        self.assertTrue(check_privacy.banned_words("src/roaming.cpp", 'get("appdata"); get("appdata");'))
        self.assertTrue(check_privacy.banned_words("src/roaming.cpp", "// appdata\nget(x);"))
        self.assertTrue(check_privacy.banned_words("src/files.cpp", 'get("appdata");'))
        self.assertTrue(check_privacy.banned_words("src/roaming.cpp", 'get("appdata"); // telemetry'))
        self.assertTrue(check_privacy.banned_words("src/roaming.cpp", 'get("localappdata"); get("localappdata");'))
        self.assertTrue(check_privacy.banned_words("src/files.cpp", 'get("localappdata");'))


class ProcessLaunchTests(unittest.TestCase):
    """#239: only the opt-in quota probes start another program."""

    def launches(self, relative, text):
        return check_privacy.process_launches(relative, text)

    def test_the_allowed_launches_pass(self):
        self.assertEqual(self.launches("ui/hidden_process.cpp", "HiddenRun run_hidden(o) { CreateProcessW(a); }"), [])
        self.assertEqual(self.launches("ui/agy_probe.cpp", "run_hidden(a); run_hidden(b);"), [])
        self.assertEqual(self.launches("ui/settings_window.cpp", 'ShellExecuteW(h, L"explore", t);'), [])

    def test_a_launch_anywhere_else_fails(self):
        for relative, text in (
            ("ui/win_app.cpp", "CreateProcessW(app, cmd);"),
            ("ui/win_app.cpp", "CreateProcessAsUserW(token, app);"),
            ("src/load.cpp", 'WinExec("x", 0);'),
            ("src/load.cpp", 'std::system("x");'),
            ("src/load.cpp", '_wsystem(L"x");'),
            ("src/load.cpp", 'FILE* f = _popen("x", "r");'),
            ("src/load.cpp", 'popen("x", "r");'),
            ("src/load.cpp", "posix_spawn(&pid, path, 0, 0, argv, envp);"),
            ("src/load.cpp", "execvp(argv[0], argv);"),
            ("src/load.cpp", "_wspawnl(_P_NOWAIT, a, a, 0);"),
            ("src/load.cpp", "pid_t pid = fork();"),
            ("cli/cli.cpp", "ShellExecuteExW(&info);"),
            ("ui/app_dialogs.cpp", 'ShellExecuteA(h, "open", u);'),
        ):
            with self.subTest(text=text):
                self.assertTrue(self.launches(relative, text))

    def test_a_new_probe_must_be_listed(self):
        self.assertTrue(self.launches("ui/gemini_probe.cpp", "const ui::HiddenRun r = ui::run_hidden(run);"))

    def test_a_use_beyond_the_allowed_count_fails(self):
        self.assertTrue(self.launches("ui/hidden_process.cpp", "CreateProcessW(a); CreateProcessW(b);"))
        self.assertTrue(self.launches("ui/settings_window.cpp", "ShellExecuteW(a); ShellExecuteW(b);"))
        self.assertTrue(self.launches("ui/codex_probe.cpp", "run_hidden(a); run_hidden(b);"))

    def test_comments_and_lookalikes_pass(self):
        self.assertEqual(self.launches("src/load.cpp", "// runs CreateProcessW in hidden_process.cpp\n"), [])
        self.assertEqual(self.launches("src/load.cpp", "/* std::system(x) */"), [])
        self.assertEqual(self.launches("src/load.cpp", "std::filesystem::path p; sqlite3_exec(db, q, 0, 0, 0);"), [])
        self.assertEqual(self.launches("src/load.cpp", "is_system(x); spawn_worker(); my_fork();"), [])


class HookModeTests(unittest.TestCase):
    def test_an_executable_hook_passes(self):
        self.assertIsNone(check_privacy.hook_mode_problem("100755 a8e19e6b 0\t.githooks/pre-commit\n"))

    def test_a_hook_without_the_executable_bit_fails(self):
        self.assertIn("100644", check_privacy.hook_mode_problem("100644 a8e19e6b 0\t.githooks/pre-commit\n"))

    def test_a_missing_hook_fails(self):
        self.assertIsNotNone(check_privacy.hook_mode_problem(""))
        self.assertIsNotNone(check_privacy.hook_mode_problem(None))


class GoldenPathTest(unittest.TestCase):
    def test_windows_paths_with_spaces_become_home_relative(self):
        line = b"  Searched C:\\Users\\alice\\.config\\Code - Insiders\\User\\x  (missing)  files 0\n"
        with mock.patch.object(check_cli_golden.os, "sep", "\\"):
            out = check_cli_golden.normalize(line, "C:\\Users\\alice", "diagnose.txt")
        self.assertEqual(out, b"  Searched <HOME>/.config/Code - Insiders/User/x  (missing)  files 0\n")

    def test_text_after_a_path_is_kept(self):
        line = b"  Searched /home/alice/.hermes  files 1\n"
        with mock.patch.object(check_cli_golden.os, "sep", "/"):
            out = check_cli_golden.normalize(line, "/home/alice", "diagnose.txt")
        self.assertEqual(out, b"  Searched <HOME>/.hermes  files 1\n")


if __name__ == "__main__":
    unittest.main()
