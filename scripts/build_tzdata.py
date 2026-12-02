#!/usr/bin/env python3
"""Pack the system IANA zoneinfo tree into data/tzdata.bin.

The data is the public-domain tz database already installed on the build
machine. Each zone keeps the offset in force before its first transition and
the UTC instant at which each later offset begins. Instants after the last
transition keep that last offset. Links share the target's table.
"""

import os
import struct
import sys
from pathlib import Path

ROOT = Path(sys.argv[1] if len(sys.argv) > 1 else "/usr/share/zoneinfo")
OUT = Path(sys.argv[2] if len(sys.argv) > 2 else "data/tzdata.bin")
SKIP_DIRS = {"posix", "right"}
SKIP_FILES = {
    "leapseconds",
    "tzdata.zi",
    "zone.tab",
    "zone1970.tab",
    "zonenow.tab",
    "iso3166.tab",
    "leap-seconds.list",
}


def parse_tzif(data: bytes):
    if len(data) < 44 or data[:4] != b"TZif":
        return None

    def body(buf: bytes, wide: bool):
        ttisut, ttisstd, leap, timecnt, typecnt, charcnt = struct.unpack_from(">6I", buf, 0)
        off = 24
        width = 8 if wide else 4
        if timecnt:
            fmt = ">" + ("q" if wide else "i") * timecnt
            times = struct.unpack_from(fmt, buf, off)
        else:
            times = ()
        off += width * timecnt
        indexes = buf[off : off + timecnt]
        off += timecnt
        types = []
        for _ in range(typecnt):
            utoff, isdst, _designation = struct.unpack_from(">iBB", buf, off)
            types.append((utoff, isdst))
            off += 6
        off += charcnt + leap * (width + 4) + ttisstd + ttisut
        return times, indexes, types, off

    _times, _indexes, _types, end32 = body(data[20:], False)
    version = data[4]
    if version >= 50:
        times, indexes, types, _end = body(data[20 + end32 + 20 :], True)
    else:
        times, indexes, types, _end = body(data[20:], False)
    if not types:
        return 0, []
    initial = next((utoff for utoff, isdst in types if not isdst), types[0][0])
    transitions = []
    for instant, index in zip(times, indexes):
        utoff = types[index][0]
        if transitions and transitions[-1][1] == utoff:
            continue
        transitions.append((int(instant), int(utoff)))
    return int(initial), transitions


def zone_name(path: Path) -> str:
    rel = path.relative_to(ROOT).as_posix()
    return rel


def main() -> None:
    parsed = {}
    aliases = {}
    for dirpath, dirnames, filenames in os.walk(ROOT):
        rel = Path(dirpath).relative_to(ROOT)
        if rel.parts and rel.parts[0] in SKIP_DIRS:
            dirnames[:] = []
            continue
        dirnames[:] = [name for name in dirnames if name not in SKIP_DIRS and not name.startswith(".")]
        for filename in filenames:
            if filename in SKIP_FILES or filename.startswith("."):
                continue
            path = Path(dirpath) / filename
            name = zone_name(path)
            if path.is_symlink():
                target = (path.parent / os.readlink(path)).resolve()
                try:
                    aliases[name] = target.relative_to(ROOT.resolve()).as_posix()
                except ValueError:
                    continue
                continue
            table = parse_tzif(path.read_bytes())
            if table is None:
                continue
            parsed[name] = table

    # A link may point at another link. Resolve to a parsed file.
    resolved = {}
    for name, target in aliases.items():
        seen = set()
        while target in aliases and target not in seen:
            seen.add(target)
            target = aliases[target]
        if target in parsed:
            resolved[name] = target

    tables = []
    index_of = {}
    for name in sorted(parsed):
        index_of[name] = len(tables)
        tables.append(parsed[name])
    zones = []
    for name in sorted(parsed):
        zones.append((name, index_of[name]))
    for name in sorted(resolved):
        if name in parsed:
            continue
        zones.append((name, index_of[resolved[name]]))
    zones.sort()

    names = bytearray()
    records = bytearray()
    times = bytearray()
    offsets = bytearray()
    cursor = 0
    for name, table_index in zones:
        initial, transitions = tables[table_index]
        encoded = name.encode("utf-8")
        records += struct.pack("<IHHiII", len(names), len(encoded), 0, initial, cursor, len(transitions))
        names += encoded
        for instant, utoff in transitions:
            times += struct.pack("<q", instant)
            offsets += struct.pack("<i", utoff)
        cursor += len(transitions)

    blob = bytearray()
    blob += b"LUTZ"
    blob += struct.pack("<IIII", 1, len(zones), len(names), cursor)
    blob += records
    blob += names
    blob += times
    blob += offsets
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(blob)
    print(f"zones {len(zones)} transitions {cursor} bytes {len(blob)} -> {OUT}")


if __name__ == "__main__":
    main()
