"""bmp2png.py IN.bmp OUT.png: a 24/32-bit BMP (the launcher's --screenshot) as a PNG, standard library only."""
import struct
import sys
import zlib
from pathlib import Path

b = Path(sys.argv[1]).read_bytes()
off = struct.unpack_from("<I", b, 10)[0]
w, h = struct.unpack_from("<ii", b, 18)
bpp = struct.unpack_from("<H", b, 28)[0]
bottom_up = h > 0
h = abs(h)
step = bpp // 8
stride = (w * step + 3) & ~3
rows = []
for y in range(h):
    r = b[off + (h - 1 - y if bottom_up else y) * stride :][: w * step]
    px = bytearray()
    for x in range(w):
        px += bytes((r[x * step + 2], r[x * step + 1], r[x * step]))
    rows.append(b"\0" + bytes(px))


def chunk(tag: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))


Path(sys.argv[2]).write_bytes(
    b"\x89PNG\r\n\x1a\n"
    + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    + chunk(b"IDAT", zlib.compress(b"".join(rows)))
    + chunk(b"IEND", b"")
)
