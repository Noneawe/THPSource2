"""Are two runs' pictures the same? python scripts/play/perf/same_frames.py DIR_A DIR_B

Compares every frame_NNNNN.png in DIR_A with the one of the same name in DIR_B (w4/run.py output: 8-bit RGB, filter 0) and prints the pixels that differ. A rendering
change that should not move a pixel (a GL state cache, draw batching) is checked by replaying one input with the old and the new build (w4/run.py, same frames) and
comparing the two directories. Exit 1 when a frame differs or is missing.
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
    left, right = Path(sys.argv[1]), Path(sys.argv[2])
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
        differ = sum(1 for i in range(0, len(a[2]), 3) if a[2][i:i + 3] != b[2][i:i + 3])
        print(f"{path.name}: {a[0]}x{a[1]}, {differ} pixels differ")
        bad += differ != 0
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
