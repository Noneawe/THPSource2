"""Weather W1: record a level headless with the (uncommitted) draw probe on: per-draw lines and per-scope arena ranges, plus the frames' pictures.

python scripts/play/w1/probe.py TAG LEVEL FRAMES SHOTS [VAR=value ...]
  -> build/w1/TAG/probe.txt (the probe), frame_NNNNN.otvh / .png, output.txt
The probe needs the patch in scripts/play/w1/probe.patch applied (git apply) and the standalone DLL rebuilt (ninja -C build/hooks/kits opentony_standalone).
"""
import os as _os; _os.makedirs(_os.path.expanduser("~/THPSource2/build/w1"), exist_ok=True)
import sys
from pathlib import Path

sys.path.insert(0, _os.path.expanduser("~/THPSource2"))
from tony import sdl3  # noqa: E402
from tony import standalone_boot as sb  # noqa: E402
from tony import standalone_warehouse as sw  # noqa: E402
from tony.hal import video  # noqa: E402

orig = sb.subprocess.run
sb.subprocess.run = lambda cmd, **kw: orig(["xvfb-run", "-a", "-s", "-screen 0 1280x1024x24", *cmd], **kw)

tag, level, frames, shots = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
d = Path(_os.path.expanduser("~/THPSource2/build/w1")) / tag
d.mkdir(parents=True, exist_ok=True)
for old in d.glob("frame_*"):
    old.unlink()
spec = d / "scenario.txt"
cap = d / "standalone.otcap"
spec.write_text(f"level {level}\nframes {frames}\nsha256 f2c7ca7cbc31abd8f748bd4afdc1e30aa1a6700ce91893b618450fd16172669c\n")
cap.unlink(missing_ok=True)
probe = d / "probe.txt"
extra = {"OT_SCENARIO": sw._wine_z_path(spec), "OT_SCENARIO_OUT": sw._wine_z_path(cap), "OT_VIDEO_DIR": sw._wine_z_path(d),
         "OT_VIDEO_SDL": sw._wine_z_path(sdl3.dll_path().parent) + "\\", "OT_VIDEO_SHOTS": shots, "OT_W1_PROBE": sw._wine_z_path(probe)}
for pair in sys.argv[5:]:
    key, value = pair.split("=", 1)
    extra[key] = value
document = {"name": f"w1{tag}", "deliveries": 4000 + 8 * frames, "every": 2, "keys": [], "masks": []}
finished, text = sb.run_standalone(f"w1-{tag}", document, extra=extra)
(d / "output.txt").write_text(text)
for path in sorted(d.glob("frame_*.ottx")):
    image = video.read_image(path)
    video.write_png(path.with_suffix(".png"), image.width, image.height, bytes(image.pixels))
    print(path.name, image.width, "x", image.height)
print(f"finished={finished}", "probe lines:", sum(1 for _ in open(probe)) if probe.exists() else 0)
