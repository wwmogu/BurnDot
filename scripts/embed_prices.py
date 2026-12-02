#!/usr/bin/env python3
"""Turn data/model_prices.json into a signed-char array MSVC can compile.

A single raw string of this size hits MSVC C2026. Signed values keep UTF-8
bytes from narrowing to char.
"""

import pathlib
import sys


def main() -> None:
    if len(sys.argv) != 3:
        raise SystemExit("usage: embed_prices.py <model_prices.json> <output.inc>")
    data = pathlib.Path(sys.argv[1]).read_bytes()
    lines = ["static const signed char kEmbeddedPrices[] = {"]
    for index in range(0, len(data), 16):
        chunk = data[index : index + 16]
        numbers = ", ".join(str(byte if byte < 128 else byte - 256) for byte in chunk)
        lines.append("    " + numbers + ",")
    lines.append("};")
    lines.append(f"static const unsigned kEmbeddedPricesSize = {len(data)};")
    pathlib.Path(sys.argv[2]).write_text("\n".join(lines) + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
