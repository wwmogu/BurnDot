#!/usr/bin/env python3
"""Fail when a file under ui/ writes a colour itself instead of taking it from the skin (#215).

Every colour on screen comes from theme::color(Role) or the skin palette, so a theme or skin change
repaints it. A colour written in the code stays the same on every skin; that shipped five times
(#113, #114, #115, #120, #124). The rule finds, outside comments and strings:

  RGB(<number> ...)                    a GDI colour literal
  D2D1::ColorF(<number> ...)           a Direct2D colour literal (clearing to 0, 0, 0, 0 is fine)
  ColorF::<Name>                       a named Direct2D colour
  GetSysColor, GetSysColorBrush        a Windows system colour
  COLOR_<NAME>                         a Windows system colour index (as in COLOR_WINDOW + 1)
  WHITE_BRUSH, BLACK_BRUSH, ...        a stock GDI colour brush (DC_BRUSH and NULL_BRUSH are fine)
  0xRRGGBB                             a six-digit hex constant

ALLOWED_FILES and ALLOWED_LITERALS list the files whose job is to define or convert colours, and the few
literals that are not a colour the skin should own. Each entry says why. tests/test_check_colors.py holds
must-fail and must-pass examples.

Known limit: a COLORREF written as 8-digit hex (0x00BBGGRR) is not caught, because bitmap masks and GUID
parts look the same.
"""

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
SUFFIXES = (".cpp", ".hpp", ".h", ".inl")

# Files whose job is colour, with the reason.
ALLOWED_FILES = {
    "ui/theme.hpp": "defines the roles: reads the skin and, in high contrast, the Windows system colours",
}
# (file, literal with spaces removed) -> reason.
ALLOWED_LITERALS = {
    ("ui/draw.hpp", "D2D1::ColorF(0u)"): "placeholder for the shared brush; every draw call sets a role colour first",
    ("ui/pixel_text.cpp", "RGB(255,255,255)"): "white text on a black bitmap makes the glyph coverage mask, never shown",
    ("ui/panel_paint.cpp", "D2D1::ColorF(0,0,0,kPixelShadowAlpha)"): "the pixel card's drop shadow: black at low "
                                                                      "alpha on every skin, skipped in high contrast",
    ("ui/panel_paint.cpp", "D2D1::ColorF(0,0,0,0.28f)"): "the smooth card's drop shadow: black at low alpha on "
                                                          "every skin, skipped in high contrast",
    ("ui/win_app.cpp", "COLOR_WINDOW"): "class brush of the Settings, choice and Report windows; each handles "
                                        "WM_ERASEBKGND with the skin colour, so the class brush is never painted",
}
# Clearing to fully transparent is not a colour.
TRANSPARENT = {"D2D1::ColorF(0,0,0,0)", "ColorF(0,0,0,0)"}

LITERAL = re.compile(
    r"""
      \bRGB\s*\(\s*[0-9][^()]*\)?
    | (?:\bD2D1::)?\bColorF\s*\(\s*[-+.0-9][^()]*\)?
    | \bColorF::[A-Z]\w*
    | \bGetSysColor(?:Brush)?\b
    | \bCOLOR_[A-Z0-9_]+\b
    | \b(?:WHITE|BLACK|GRAY|LTGRAY|DKGRAY)_BRUSH\b
    | \b0[xX][0-9A-Fa-f]{6}\b
    """,
    re.VERBOSE,
)
COMMENTS_OR_STRINGS = re.compile(
    r"""/\*.*?\*/ | //[^\n]* | \b(?:u8|u|U|L)?R"(?P<d>[^ ()\\\s]{0,16})\(.*?\)(?P=d)" | "(?:\\.|[^"\\\n])*" | '(?:\\.|[^'\\\n])*'""",
    re.DOTALL | re.VERBOSE,
)


def blank(match):
    return re.sub(r"[^\n]", " ", match[0])


def findings(relative, text):
    """(line, literal) pairs in one file that the rule refuses."""
    if relative in ALLOWED_FILES:
        return []
    code = COMMENTS_OR_STRINGS.sub(blank, text)
    found = []
    for number, line in enumerate(code.splitlines(), 1):
        for match in LITERAL.finditer(line):
            literal = re.sub(r"\s+", "", match[0])
            if literal in TRANSPARENT or (relative, literal) in ALLOWED_LITERALS:
                continue
            found.append((number, literal))
    return found


def main() -> int:
    failed = False
    for path in sorted((ROOT / "ui").rglob("*")):
        if not path.is_file() or path.suffix not in SUFFIXES:
            continue
        relative = path.relative_to(ROOT).as_posix()
        for number, literal in findings(relative, path.read_text(encoding="utf-8-sig")):
            print(f"{relative}:{number}: colour written in the code ({literal}); take it from theme::color or the skin")
            failed = True
    if failed:
        return 1
    print("colour check ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
