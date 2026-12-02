"""A headless quick start timed with the FPS log and, optionally, the sampling profiler (x86-64 build under Wine, no draw-stream recording, as in the player's run + Xvfb, llvmpipe: the GPU numbers mean nothing, the game's CPU time does).

python scripts/play/perf/run.py TAG LEVEL POLLS [SCRIPT] [VAR=value ...]
  LEVEL: the quick start's level (1 = School II, 3 = New York). SCRIPT: an input script (scripts/input_log_to_script.py), or `-` for standing still.
  OT_PROFILE=1 is turned into a samples file: build/perf/TAG/samples.txt (name it with scripts/play/perf/profile.py).
  -> build/perf/TAG/run.txt; prints the `video: frame split` lines' averages.
"""
import os as _os
import re
import sys
from pathlib import Path

ROOT = Path(_os.path.expanduser("~/THPSource2"))
sys.path.insert(0, str(ROOT))
from tony import sdl3
from tony import standalone_boot as sb
from tony import standalone_warehouse as sw

sb.set_arch(64)
orig = sb.subprocess.run
sb.subprocess.run = lambda cmd, **kw: orig(["xvfb-run", "-a", "-s", "-screen 0 1280x1024x24", *cmd], **kw)
tag, level, polls = sys.argv[1], sys.argv[2], int(sys.argv[3])
script = sys.argv[4] if len(sys.argv) > 4 and "=" not in sys.argv[4] else "-"
d = ROOT / "build" / "perf" / tag
d.mkdir(parents=True, exist_ok=True)
extra = {"OT_QUICK_START": f"{level},1", "OT_QUICK_MODE": "single", "OT_UNLOCK": "levels,skaters,cheats", "OT_FPS": "log", "OT_FRAME_RATE": "120",
         "OT_VIDEO_DIR": sw._wine_z_path(d), "OT_VIDEO_NORECORD": "1", "OT_VIDEO_SDL": sw._wine_z_path(sdl3.dll_path("x64").parent) + "\\"}
if script != "-":
    extra["OT_INPUT_LOG"] = sw._wine_z_path(Path(script).resolve())
for pair in sys.argv[4:]:
    if "=" in pair:
        key, value = pair.split("=", 1)
        extra[key] = value
if extra.get("OT_PROFILE") == "1":
    extra["OT_PROFILE"] = sw._wine_z_path(d / "samples.txt")
document = {"name": f"perf{tag}", "deliveries": 2 * polls + 4000, "every": 2000, "keys": [], "masks": []}
finished, text = sb.run_standalone(f"perf-{tag}", document, extra=extra)
(d / "run.txt").write_text(text)
rows = []
for line in text.splitlines():
    m = re.match(r"video: frame split ([\d.]+) ms \| game update ([\d.]+) \(frame limiter wait ([\d.]+)\), game drawing ([\d.]+) \| video calls ([\d.]+).* \| present ([\d.]+)", line)
    if m:
        rows.append([float(x) for x in m.groups()])
rows = rows[8:]   # past the load
if rows:
    names = ["frame", "update", "limiter wait", "drawing", "video calls", "present"]
    print(tag, "finished" if finished else "NOT finished", len(rows), "half seconds:", ", ".join(f"{n} {sum(r[i] for r in rows) / len(rows):.2f}" for i, n in enumerate(names)))
else:
    print(tag, "no frame split lines", "finished" if finished else "NOT finished")
for line in text.splitlines():
    if "FATAL" in line or line.startswith(("CRASH", "profile:")):
        print(line[:300])
