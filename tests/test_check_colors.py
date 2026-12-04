"""Examples that scripts/check_colors.py must fail and must pass (#215)."""

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import check_colors  # noqa: E402

PAINTER = "ui/panel_paint.cpp"


def found(text, relative=PAINTER):
    return [literal for _, literal in check_colors.findings(relative, text)]


class ColourLiteralTests(unittest.TestCase):
    def test_colour_literals_in_a_painter_fail(self):
        for line in (
            "SetTextColor(dc, RGB(255, 255, 255));",
            "brush->SetColor(D2D1::ColorF(0.2f, 0.4f, 0.6f));",
            "brush->SetColor(D2D1::ColorF(0x336699));",
            "rt->Clear(D2D1::ColorF(D2D1::ColorF::White));",
            "const auto fill = GetSysColor(COLOR_WINDOW);",
            "HBRUSH b = GetSysColorBrush(COLOR_BTNFACE);",
            "constexpr unsigned kInk = 0x1f2937;",
            "SetDCBrushColor(dc, RGB (240, 240, 240));",
            "wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);",
            "FillRect(dc, &rc, GetSysColorBrush(COLOR_BTNFACE));",
            "wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));",
            "FillRect(dc, &rc, static_cast<HBRUSH>(GetStockObject(DKGRAY_BRUSH)));",
        ):
            with self.subTest(line=line):
                self.assertTrue(found(line), line)

    def test_role_colours_and_conversions_pass(self):
        for line in (
            "brush->SetColor(D2D1::ColorF(theme::color(Role::Ink)));",
            "brush->SetColor(D2D1::ColorF(rim_rgb));",
            "SetDCBrushColor(dc, RGB((color >> 16) & 255, (color >> 8) & 255, color & 255));",
            "rt->Clear(D2D1::ColorF(0, 0, 0, 0));",
            "SelectObject(dc, GetStockObject(DC_BRUSH));",
            "wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(NULL_BRUSH));",
            "header.bV5AlphaMask = 0xFF000000;",
            "constexpr GUID id = {0x608d3df8, 0x8128, 0x4aa7, {0xa4, 0x28}};",
            "// RGB(255, 255, 255) in a comment",
            'const char* text = "RGB(1, 2, 3)";',
        ):
            with self.subTest(line=line):
                self.assertEqual(found(line), [], line)

    def test_an_allowed_literal_passes_only_in_its_own_file(self):
        line = "SetTextColor(dc_, RGB(255, 255, 255));"
        self.assertEqual(found(line, "ui/pixel_text.cpp"), [])
        self.assertTrue(found(line, "ui/ball_window.cpp"))
        self.assertTrue(found("SetTextColor(dc_, RGB(255, 255, 254));", "ui/pixel_text.cpp"))

    def test_the_colour_files_may_write_colours(self):
        self.assertEqual(found("const COLORREF c = GetSysColor(id);", "ui/theme.hpp"), [])
        self.assertEqual(found("return system_rgb(COLOR_WINDOW);", "ui/theme.hpp"), [])

    def test_the_window_class_brush_is_allowed_only_in_win_app(self):
        line = "settings.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);"
        self.assertEqual(found(line, "ui/win_app.cpp"), [])
        self.assertTrue(found(line, "ui/report_window.cpp"))
        self.assertTrue(found(line.replace("COLOR_WINDOW", "COLOR_BTNFACE"), "ui/win_app.cpp"))

    def test_every_allowed_entry_has_a_reason_and_a_file(self):
        for (relative, _), reason in check_colors.ALLOWED_LITERALS.items():
            self.assertTrue((ROOT / relative).is_file(), relative)
            self.assertTrue(reason.strip())
        for relative, reason in check_colors.ALLOWED_FILES.items():
            self.assertTrue((ROOT / relative).is_file(), relative)
            self.assertTrue(reason.strip())

    def test_main_passes(self):
        self.assertEqual(check_colors.main(), 0)


if __name__ == "__main__":
    unittest.main()
