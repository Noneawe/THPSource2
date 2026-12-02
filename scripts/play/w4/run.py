"""Weather W4: a player's input script replayed in a quick start with OT_ATMOSPHERE, pictures at chosen frames (32-bit, SDL GL under Wine + Xvfb, llvmpipe).

python scripts/play/w4/run.py SCRIPT TAG LEVEL POLLS FRAMES [VAR=value ...]    FRAMES: comma list, e.g. 600,1500,3000
  e.g.  python scripts/input_log_to_script.py RUN/input.txt -o build/w4/ny.txt
        python scripts/play/w4/run.py build/w4/ny.txt nynight 3 5000 600,1500,3000 OT_ATMOSPHERE=hour=23.5 OT_FRAME_RATE=120
  -> build/w4/shots/TAG/frame_NNNNN.png (right colours), output.txt
"""
import os as _os
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(_os.path.expanduser("~/THPSource2"))
sys.path.insert(0, str(ROOT))
from tony import sdl3
from tony import standalone_boot as sb
from tony import standalone_warehouse as sw
from tony.hal import video


def write_png(path, width, height, rgb):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    raw = b"".join(b"\0" + rgb[row * width * 3:(row + 1) * width * 3] for row in range(height))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    Path(path).write_bytes(png + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


orig = sb.subprocess.run
sb.subprocess.run = lambda cmd, **kw: orig(["xvfb-run", "-a", "-s", "-screen 0 1280x1024x24", *cmd], **kw)
script, tag, level, polls, frames = Path(sys.argv[1]).resolve(), sys.argv[2], sys.argv[3], int(sys.argv[4]), sys.argv[5]
d = ROOT / "build" / "w4" / "shots" / tag
d.mkdir(parents=True, exist_ok=True)
for old in d.glob("frame_*"):
    old.unlink()
extra = {"OT_INPUT_LOG": sw._wine_z_path(script), "OT_QUICK_START": f"{level},1", "OT_QUICK_MODE": "single", "OT_UNLOCK": "levels,skaters,cheats",
         "OT_PSX_COLOR": "1", "OT_FOG_DISTANCE": "off",
         "OT_VIDEO_DIR": sw._wine_z_path(d), "OT_VIDEO_SDL": sw._wine_z_path(sdl3.dll_path().parent) + "\\", "OT_VIDEO_SHOTS": frames}
for pair in sys.argv[6:]:
    key, value = pair.split("=", 1)
    extra[key] = value
document = {"name": f"w4{tag}", "deliveries": 2 * polls + 4000, "every": 2000, "keys": [], "masks": []}
finished, text = sb.run_standalone(f"w4-{tag}", document, extra=extra)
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
for path in d.glob("frame_*.otvh"):   # the recorded stream of every frame (about 200 KB each): not wanted
    path.unlink()
print(tag, "finished" if finished else "NOT finished", len(list(d.glob("frame_*.png"))), "frames")
