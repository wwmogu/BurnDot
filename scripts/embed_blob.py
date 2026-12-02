#!/usr/bin/env python3
"""Write a binary file as a C unsigned-char array."""

import sys

data = open(sys.argv[1], "rb").read()
name = sys.argv[3]
lines = [f"static const unsigned char {name}[] = {{"]
row = "  "
for index, byte in enumerate(data):
    row += f"0x{byte:02x},"
    if index % 16 == 15:
        lines.append(row)
        row = "  "
if row.strip():
    lines.append(row)
lines.append("};")
lines.append(f"static const unsigned {name}Size = {len(data)};")
lines.append("")
open(sys.argv[2], "w", encoding="utf-8").write("\n".join(lines))
