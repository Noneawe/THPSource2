"""Weather W7: the loops' seams as a picture: for each WAV in a folder (OT_AMBIENCE_DUMP), the last and the first 15 ms of the loop joined, both channels.

python scripts/play/w7/seam.py FOLDER  -> FOLDER/seams.png (one row a loop; the red line is the seam) and each loop's step across the seam against its own steps
"""
import struct
import sys
import wave
import zlib
from pathlib import Path

folder = Path(sys.argv[1])
files = sorted(folder.glob("*.wav"))
W, H = 960, 120
rows = []
for f in files:
    w = wave.open(str(f))
    rate, n = w.getframerate(), w.getnframes()
    data = struct.unpack("<%dh" % (n * 2), w.readframes(n))
    half = int(rate * 0.015)
    frames = list(range(n - half, n)) + list(range(0, half))
    canvas = bytearray(b"\x18" * (W * H * 3))
    for c, colour in ((0, (90, 200, 255)), (1, (255, 200, 90))):
        values = [data[2 * k + c] for k in frames]
        for x in range(W):
            v = values[x * len(values) // W]
            y = int(H / 2 - v / 32768 * (H / 2 - 2))
            for yy in (y, y + 1):
                if 0 <= yy < H:
                    canvas[(yy * W + x) * 3:(yy * W + x) * 3 + 3] = bytes(colour)
        steps = sorted(abs(data[2 * k + c] - data[2 * (k - 1) + c]) for k in range(1, n))
        seam = abs(data[c] - data[2 * (n - 1) + c])
        print(f"{f.stem:18s} ch{c}: seam step {seam:5d}  loop's median step {steps[len(steps) // 2]:5d}, 99.9 % {steps[len(steps) * 999 // 1000]:5d}  ({n / rate:.1f} s)")
    for y in range(H):
        canvas[(y * W + W // 2) * 3:(y * W + W // 2) * 3 + 3] = b"\xff\x30\x30"
    rows.append(bytes(canvas))


def chunk(tag, body):
    return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)


raw = b"".join(b"\0" + row[y * W * 3:(y + 1) * W * 3] for row in rows for y in range(H))
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H * len(rows), 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
(folder / "seams.png").write_bytes(png)
print(folder / "seams.png", "rows:", " ".join(f.stem for f in files))
