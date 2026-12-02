"""Split screen SS2: a launcher-style Split Screen launch headless (OT_SPLIT_SCREEN, OT_P1_INPUT, OT_P2_INPUT), pictures at chosen frames (32-bit, SDL GL under Wine + Xvfb).

python scripts/play/ss2/shot.py TAG LEVEL POLLS FRAMES [poll:key:hold ...] [VAR=value ...]    FRAMES: comma list, e.g. 300,600
  e.g.  python scripts/play/ss2/shot.py side 0 1400 400,600 OT_SPLIT_SCREEN=mode=4,layout=side,p2=1:0 OT_P2_INPUT=pad2 OT_INPUT_LOG=x.txt
  -> build/ss2/TAG/frame_NNNNN.png, output.txt (run.txt: the split: lines; OT_INPUT_TRACE=1 adds both ports' action masks)
"""
import os as _os
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(_os.path.expanduser("~/THPSource2"))
sys.path.insert(0, str(ROOT))
from tony import sdl3  # noqa: E402
from tony import standalone_boot as sb  # noqa: E402
from tony import standalone_warehouse as sw  # noqa: E402
from tony.hal import video  # noqa: E402


def write_png(path, width, height, rgb):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    raw = b"".join(b"\0" + rgb[row * width * 3:(row + 1) * width * 3] for row in range(height))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    Path(path).write_bytes(png + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


orig = sb.subprocess.run
sb.subprocess.run = lambda cmd, **kw: orig(["xvfb-run", "-a", "-s", "-screen 0 1280x1024x24", *cmd], **kw)
tag, level, polls, frames = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
d = ROOT / "build" / "ss2" / tag
d.mkdir(parents=True, exist_ok=True)
for old in d.glob("frame_*"):
    old.unlink()
extra = {"OT_QUICK_START": f"{level},0", "OT_QUICK_MODE": "", "OT_INITIALS": "TST",
         "OT_VIDEO_DIR": sw._wine_z_path(d), "OT_VIDEO_SDL": sw._wine_z_path(sdl3.dll_path().parent) + "\\", "OT_VIDEO_SHOTS": frames}
keys = []
for arg in sys.argv[5:]:
    if "=" in arg:
        key, value = arg.split("=", 1)
        extra[key] = value
    else:
        poll, key, hold = arg.split(":")
        keys.append({"poll": int(poll), "key": key, "hold": int(hold)})
document = {"name": f"ss2{tag}", "deliveries": 2 * polls + 4000, "every": 2000, "keys": keys, "masks": []}
finished, text = sb.run_standalone(f"ss2-{tag}", document, extra=extra)
(d / "output.txt").write_text(text)
for path in sorted(d.glob("frame_*.ottx")):
    image = video.read_image(path)
    pixels = bytes(image.pixels)
    rgb = bytearray(image.width * image.height * 3)
    rgb[0::3] = pixels[2::4]
    rgb[1::3] = pixels[1::4]
    rgb[2::3] = pixels[0::4]
    write_png(path.with_suffix(".png"), image.width, image.height, bytes(rgb))
    path.unlink()
for path in d.glob("frame_*.otvh"):
    path.unlink()
for line in text.splitlines():
    if "FATAL" in line or line.startswith("CRASH") or "session:" in line or "quick start" in line or line.startswith("split"):
        print(line[:300])
print(tag, "finished" if finished else "NOT finished", len(list(d.glob("frame_*.png"))), "frames", "stop:", sw.fatal_line(text)[:300])
