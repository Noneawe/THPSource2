"""Each level's career goals, as the level table words them (stats.hpp kLevelGoals, Stats > Levels > a level's page).

Usage: .tools/venv/bin/python scripts/play/stats/goal_names.py [build/static/thawk2_static.img]

A goal's words are the level record's row text: 0x0053c1f8 + level * 0x1ac + 0xb8 + goal * 0x18, a pointer at +0x10 (plan stats.md, S12). Ten rows a level; a row
whose pointer is 0 or whose text is empty ends the list. Contest levels' rows read "Temp Score" or the medals.
"""
import struct
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from gap_totals import LEVEL_STRIDE, LEVEL_TABLE, load  # noqa: E402


def text(read, address):
    out = b""
    while len(out) < 200:
        chunk = read(address + len(out), 1)
        if chunk == b"\0":
            break
        out += chunk
    return out.decode("latin1")


def main():
    read = load(sys.argv[1] if len(sys.argv) > 1 else "build/static/thawk2_static.img")
    for level in range(13):
        row = []
        for goal in range(10):
            at = LEVEL_TABLE + level * LEVEL_STRIDE + 0xB8 + goal * 0x18
            words = struct.unpack_from("<I", read(at + 0x10, 4))[0]
            try:
                row.append(text(read, words) if words else "")
            except KeyError:
                row.append("?" + hex(words))
        print(level, row)


if __name__ == "__main__":
    main()
