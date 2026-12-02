"""Weather W4 prototype: score the dumped world textures for "lit" (window grids, lamps, signs) and make a contact sheet.

python scripts/play/w4/litscore.py DUMPDIR TAG   e.g. TAG pc-L3 (New York): the textures the strict rule calls lit
"""
import struct
import sys
import zlib
from pathlib import Path


def read_png(path):
    data = Path(path).read_bytes()
    pos = 8
    idat = b""
    while pos < len(data):
        n, = struct.unpack_from(">I", data, pos)
        typ = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + n]
        if typ == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
        elif typ == b"IDAT":
            idat += body
        pos += 12 + n
    assert depth == 8 and ctype in (2, 6), (depth, ctype)
    bpp = 4 if ctype == 6 else 3
    raw = zlib.decompress(idat)
    rows = []
    prev = bytearray(w * bpp)
    p = 0
    for _ in range(h):
        f = raw[p]; line = bytearray(raw[p + 1:p + 1 + w * bpp]); p += 1 + w * bpp
        for i in range(len(line)):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        rows.append(line); prev = line
    px = []
    for line in rows:
        for x in range(w):
            r, g, b = line[x * bpp:x * bpp + 3]
            al = line[x * bpp + 3] if bpp == 4 else 255
            px.append((r, g, b, al))
    return w, h, px


def write_png(path, w, h, rgb):
    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)
    raw = b"".join(b"\0" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def score(px):
    """(bright share of the opaque texels, dark share, warm tint of the bright ones (r - b), their saturation)"""
    n = bright = dark = 0
    tint = sat = 0
    for r, g, b, a in px:
        if a < 128:
            continue
        n += 1
        mx = max(r, g, b); mn = min(r, g, b)
        y = 0.299 * r + 0.587 * g + 0.114 * b
        if y >= 190:
            bright += 1; tint += r - b; sat += mx - mn
        elif y <= 110:
            dark += 1
    if n == 0 or bright == 0:
        return 0.0, 0.0, 0.0, 0.0
    return bright / n, dark / n, tint / bright, sat / bright


def lit(sc):
    share, dark, tint, sat = sc
    return (tint >= 25 or sat >= 70) and 0.04 <= share <= 0.9 and (dark >= 0.10 or share >= 0.40)


if __name__ == "__main__":
    d = Path(sys.argv[1]); tag = sys.argv[2]
    out = sys.argv[3] if len(sys.argv) > 3 else None
    rows = [l.rstrip("\n").split("\t") for l in (d / "index.tsv").read_text().splitlines() if not l.startswith("#")]
    sel = [r for r in rows if r[9] == tag and r[5] in ("world", "both", "unknown")]
    print(len(sel), "textures in", tag)
    res = []
    for r in sel:
        w, h, px = read_png(d / (r[0] + ".png"))
        s = score(px)
        res.append((r[0], w, h, r[5], r[4], s, lit(s)))
    for t in res:
        if t[6]:
            print(t[0], t[1], t[2], t[3], t[4], "share {:.2f} dark {:.2f} tint {:.0f} sat {:.0f}".format(*t[5]))


_FONT = {"0": "111101101101111", "1": "010110010010111", "2": "111001111100111", "3": "111001111001111", "4": "101101111001001",
         "5": "111100111001111", "6": "111100111101111", "7": "111001001001001", "8": "111101111101111", "9": "111101111001111"}


def sheet(d, keys, out, cols=10, cell=96, start=None):
    rows_n = (len(keys) + cols - 1) // cols
    W, H = cols * cell, rows_n * cell
    rgb = bytearray([40, 40, 40] * W * H)
    for i, key in enumerate(keys):
        w, h, px = read_png(d / (key + ".png"))
        s = min(cell - 4, 3 * max(w, h)) / max(w, h)
        tw, th = int(w * s), int(h * s)
        ox, oy = (i % cols) * cell + 2, (i // cols) * cell + 2
        for y in range(th):
            for x in range(tw):
                r, g, b, a = px[int(y / s) * w + int(x / s)]
                if a < 128:
                    r, g, b = 255, 0, 255
                o = ((oy + y) * W + ox + x) * 3
                rgb[o:o + 3] = bytes((r, g, b))
        if start is not None:
            for ci, ch in enumerate(str(start + i)):
                for fy in range(5):
                    for fx in range(3):
                        if _FONT[ch][fy * 3 + fx] == "1":
                            for sy in range(2):
                                for sx in range(2):
                                    o = ((oy + fy * 2 + sy + 1) * W + ox + ci * 8 + fx * 2 + sx + 1) * 3
                                    rgb[o:o + 3] = bytes((255, 255, 0))
    write_png(out, W, H, rgb)



