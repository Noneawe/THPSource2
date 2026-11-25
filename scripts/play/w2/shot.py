"""Weather W2: a level headless (SDL GL under Wine + Xvfb) with OT_ATMOSPHERE set, one frame kept as a correct-colour PNG.

python scripts/play/w2/shot.py TAG LEVEL FRAME [VAR=value ...]     e.g.  shot.py ny_night 3 90 OT_ATMOSPHERE=hour=23.5
  -> build/w2/TAG/frame.png (+ frame.bgrx raw, output.txt)
python scripts/play/w2/shot.py --diff A B       the difference of two TAGs' frames: mean and worst step per channel, how many pixels differ by more than 1
python scripts/play/w2/shot.py --sheet OUT COLUMNS TAG [TAG ...]    the frames side by side in a grid -> build/w2/OUT.png
(32-bit build under Wine, llvmpipe: pictures are of the program, not of the player's GPU.)
"""
import os
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(os.path.expanduser("~/THPSource2"))
OUT = ROOT / "build" / "w2"


def read_frame(tag):
    data = (OUT / tag / "frame.bgrx").read_bytes()
    width, height = struct.unpack_from("<II", data, 0)
    return width, height, data[8:]


def write_png(path, width, height, rgb):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    stride = width * 3
    raw = b"".join(b"\0" + rgb[row * stride:(row + 1) * stride] for row in range(height))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
    Path(path).write_bytes(png)


def bgrx_to_rgb(width, height, pixels):
    rgb = bytearray(width * height * 3)
    rgb[0::3] = pixels[2::4]
    rgb[1::3] = pixels[1::4]
    rgb[2::3] = pixels[0::4]
    return bytes(rgb)


def shot(tag, level, frame, extra_env):
    sys.path.insert(0, str(ROOT))
    from tony import sdl3
    from tony import standalone_boot as sb
    from tony import standalone_warehouse as sw
    from tony.hal import video

    orig = sb.subprocess.run
    sb.subprocess.run = lambda cmd, **kw: orig(["xvfb-run", "-a", "-s", "-screen 0 1280x1024x24", *cmd], **kw)
    d = OUT / tag
    d.mkdir(parents=True, exist_ok=True)
    for old in d.glob("frame_*"):
        old.unlink()
    spec = d / "scenario.txt"
    cap = d / "standalone.otcap"
    frames = frame + 10
    spec.write_text(f"level {level}\nframes {frames}\nsha256 f2c7ca7cbc31abd8f748bd4afdc1e30aa1a6700ce91893b618450fd16172669c\n")
    cap.unlink(missing_ok=True)
    extra = {"OT_SCENARIO": sw._wine_z_path(spec), "OT_SCENARIO_OUT": sw._wine_z_path(cap), "OT_VIDEO_DIR": sw._wine_z_path(d),
             "OT_VIDEO_SDL": sw._wine_z_path(sdl3.dll_path().parent) + "\\", "OT_VIDEO_SHOTS": str(frame)}
    extra.update(extra_env)
    document = {"name": f"w2{tag}", "deliveries": 4000 + 8 * frames, "every": 2, "keys": [], "masks": []}
    finished, text = sb.run_standalone(f"w2-{tag}", document, extra=extra)
    (d / "output.txt").write_text(text)
    path = d / f"frame_{frame:05d}.ottx"
    image = video.read_image(path)
    (d / "frame.bgrx").write_bytes(struct.pack("<II", image.width, image.height) + bytes(image.pixels))
    write_png(d / "frame.png", image.width, image.height, bgrx_to_rgb(image.width, image.height, bytes(image.pixels)))
    for old in d.glob("frame_*"):
        old.unlink()
    notes = [line for line in text.splitlines() if line.startswith(("options: atmosphere", "video: atmosphere"))]
    print(tag, image.width, "x", image.height, "finished" if finished else "NOT finished", *notes)


def diff(a, b):
    wa, ha, pa = read_frame(a)
    wb, hb, pb = read_frame(b)
    assert (wa, ha) == (wb, hb), "different sizes"
    worst = [0, 0, 0]
    total = [0, 0, 0]
    over1 = 0
    over4 = 0
    histogram = {}
    for i in range(0, len(pa), 4):
        biggest = 0
        for c in range(3):
            d = abs(pa[i + c] - pb[i + c])
            total[c] += d
            if d > worst[c]:
                worst[c] = d
            biggest = max(biggest, d)
        over1 += biggest > 1
        over4 += biggest > 4
        histogram[biggest] = histogram.get(biggest, 0) + 1
    n = wa * ha
    print(f"{a} vs {b}: {wa}x{ha}  mean step (b,g,r) {total[0]/n:.3f} {total[1]/n:.3f} {total[2]/n:.3f}  worst {worst}  pixels over 1: {over1} ({100*over1/n:.2f}%)  over 4: {over4}")
    print("  largest-channel difference histogram:", dict(sorted(histogram.items())[:8]))
    return over1


def sheet(out, columns, tags):
    frames = [read_frame(t) for t in tags]
    width, height = frames[0][0], frames[0][1]
    rows = (len(frames) + columns - 1) // columns
    total_w, total_h = width * columns, height * rows
    canvas = bytearray(total_w * total_h * 3)
    for index, (w, h, pixels) in enumerate(frames):
        rgb = bgrx_to_rgb(w, h, pixels)
        x0, y0 = (index % columns) * width, (index // columns) * height
        for row in range(h):
            start = ((y0 + row) * total_w + x0) * 3
            canvas[start:start + w * 3] = rgb[row * w * 3:(row + 1) * w * 3]
    write_png(OUT / f"{out}.png", total_w, total_h, bytes(canvas))
    print(OUT / f"{out}.png", total_w, "x", total_h, "order:", " ".join(tags))


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    if sys.argv[1] == "--diff":
        diff(sys.argv[2], sys.argv[3])
    elif sys.argv[1] == "--sheet":
        sheet(sys.argv[2], int(sys.argv[3]), sys.argv[4:])
    else:
        env = dict(pair.split("=", 1) for pair in sys.argv[4:])
        shot(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), env)
