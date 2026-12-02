"""Are two runs' pictures the same? python scripts/play/perf/same_frames.py DIR_A DIR_B [--except X0,Y0,X1,Y1 ...]

Compares every frame_NNNNN.png in DIR_A with the one of the same name in DIR_B (w4/run.py output: 8-bit RGB, filter 0) and prints the pixels that differ. A rendering
change that should not move a pixel (a GL state cache, draw batching) is checked by replaying one input with the old and the new build (w4/run.py, same frames) and
comparing the two directories. Exit 1 when a frame differs or is missing. --except leaves a rectangle out (inclusive pixels, repeatable): with OT_FPS on, the counter's
digits differ between any two runs, `--except 600,0,639,20` at 640 x 480 (the box of the pixels that differ is printed).
"""
import struct
import sys
import zlib
from pathlib import Path


def read_png(path):
    data, pos, width, height, idat = Path(path).read_bytes(), 8, 0, 0, b""
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        tag, body = data[pos + 4:pos + 8], data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            width, height = struct.unpack(">II", body[:8])
        elif tag == b"IDAT":
            idat += body
    raw, stride = zlib.decompress(idat), width * 3 + 1
    return width, height, b"".join(raw[row * stride + 1:(row + 1) * stride] for row in range(height))


def main():
    args, skip = sys.argv[1:], []
    while "--except" in args:
        at = args.index("--except")
        skip.append(tuple(int(v) for v in args[at + 1].split(",")))
        del args[at:at + 2]
    left, right = Path(args[0]), Path(args[1])
    bad = 0
    frames = sorted(left.glob("frame_*.png"))
    if not frames:
        print(f"no frames in {left}")
        return 1
    for path in frames:
        other = right / path.name
        if not other.exists():
            print(f"{path.name}: missing in {right}")
            bad += 1
            continue
        a, b = read_png(path), read_png(other)
        if a[:2] != b[:2]:
            print(f"{path.name}: size {a[0]}x{a[1]} vs {b[0]}x{b[1]}")
            bad += 1
            continue
        width = a[0]
        points = [(i // 3 % width, i // 3 // width) for i in range(0, len(a[2]), 3) if a[2][i:i + 3] != b[2][i:i + 3]]
        points = [(x, y) for x, y in points if not any(x0 <= x <= x1 and y0 <= y <= y1 for x0, y0, x1, y1 in skip)]
        differ = len(points)
        box = f" (in {min(x for x, _ in points)},{min(y for _, y in points)}..{max(x for x, _ in points)},{max(y for _, y in points)})" if points else ""
        print(f"{path.name}: {a[0]}x{a[1]}, {differ} pixels differ{box}")
        bad += differ != 0
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
