"""Weather W1: replay a player's input script (scripts/input_log_to_script.py) headless with the draw probe on; no pictures, so no .otvh per frame.

python scripts/play/w1/replay.py SCRIPT POLLS TAG LEVEL [EVERY] [VIDEO=1] [VAR=value ...]   (EVERY: probe every n-th frame's draws, default 60; effect frames always)
  -> build/w1/TAG/probe.txt, output.txt
"""
import os as _os; _os.makedirs(_os.path.expanduser("~/THPSource2/build/w1"), exist_ok=True)
import sys
from pathlib import Path

sys.path.insert(0, _os.path.expanduser("~/THPSource2"))
from tony import sdl3  # noqa: E402
from tony import standalone_boot as sb  # noqa: E402
from tony import standalone_warehouse as sw  # noqa: E402

orig = sb.subprocess.run
sb.subprocess.run = lambda cmd, **kw: orig(["xvfb-run", "-a", "-s", "-screen 0 1280x1024x24", *cmd], **kw)
sb.set_arch(64)
script, polls, tag, level = Path(sys.argv[1]).resolve(), int(sys.argv[2]), sys.argv[3], sys.argv[4]
every = sys.argv[5] if len(sys.argv) > 5 and sys.argv[5].isdigit() else "60"
d = Path(_os.path.expanduser("~/THPSource2/build/w1")) / tag
d.mkdir(parents=True, exist_ok=True)
probe = d / "probe.txt"
extra = {"OT_INPUT_LOG": sw._wine_z_path(script), "OT_QUICK_START": f"{level},1", "OT_QUICK_MODE": "single", "OT_UNLOCK": "levels,skaters,cheats",
         "OT_PSX_COLOR": "1", "OT_FRAME_RATE": "120", "OT_FOG_DISTANCE": "off", "OT_W1_PROBE": sw._wine_z_path(probe), "OT_W1_EVERY": every}
for pair in sys.argv[5:]:
    if pair == "VIDEO=1":   # keep every frame's primitive stream (.otvh) in the folder: large (about 200 KB a frame)
        extra["OT_VIDEO_DIR"] = sw._wine_z_path(d)
        extra["OT_VIDEO_SDL"] = sw._wine_z_path(sdl3.dll_path("x64").parent) + "\\"
        extra["OT_VIDEO_SHOTS"] = "0"
    elif "=" in pair:
        key, value = pair.split("=", 1)
        extra[key] = value
document = {"name": f"w1r{tag}", "deliveries": 2 * polls + 4000, "every": 2000, "keys": [], "masks": []}
finished, text = sb.run_standalone(f"w1r-{tag}", document, extra=extra)
(d / "output.txt").write_text(text)
print(f"finished={finished}", "probe lines:", sum(1 for _ in open(probe)) if probe.exists() else 0)
