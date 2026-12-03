"""The gaps each level has, from the retail gap checklist in a static image (stats.hpp kLevelGapTotals).

Usage: .tools/venv/bin/python scripts/play/stats/gap_totals.py [build/static/thawk2_static.img]

The table at 0x00541990 has 0x2c-byte entries (+0 a word, 0 ends it; +4 the id, 0xfffe a header; +8 the name); a level's gaps are the entries whose
id % 10000 lies in the level record's range (0x0053c1f8 + level * 0x1ac, +0xb0 .. +0xb4). Counted by name, case ignored, as the launcher's gaps_found counts.
"""
import struct
import sys

GAP_TABLE, GAP_STRIDE = 0x00541990, 0x2C
LEVEL_TABLE, LEVEL_STRIDE = 0x0053C1F8, 0x1AC


def load(path):
    data = open(path, "rb").read()
    magic, _version, base, _ts, _size, count = struct.unpack_from("<4s5I", data, 0)
    assert magic == b"OTSD", "not a static image"
    at, parts = 24, []
    for _ in range(count):
        parts.append(struct.unpack_from("<2I", data, at))
        at += 8
    segments = []
    for va, length in parts:
        segments.append((va if va >= base else base + va, data[at:at + length]))
        at += length

    def read(address, size):
        for start, blob in segments:
            if start <= address < start + len(blob):
                return blob[address - start:address - start + size]
        raise KeyError(hex(address))

    return read


def main():
    read = load(sys.argv[1] if len(sys.argv) > 1 else "build/static/thawk2_static.img")
    gaps, address = [], GAP_TABLE
    while True:
        entry = read(address, GAP_STRIDE)
        word, ident = struct.unpack_from("<IH", entry, 0)
        if word == 0:
            break
        if ident != 0xFFFE:
            gaps.append((ident % 10000, entry[8:].split(b"\0")[0].decode("latin1").lower()))
        address += GAP_STRIDE
    totals = []
    for level in range(13):
        low, high = struct.unpack_from("<ii", read(LEVEL_TABLE + level * LEVEL_STRIDE + 0xB0, 8))
        totals.append(len({name for ident, name in gaps if low <= ident <= high}))
        print(level, low, high, totals[-1])
    print("kLevelGapTotals (levels 10..12 share the Hangar's range: 0 there):", totals[:10] + [0, 0, 0])


if __name__ == "__main__":
    main()
