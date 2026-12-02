"""The frame split of runs kept by windows_rig.sh: python scripts/play/perf/windows_compare.py LABEL [LABEL ...]

At a frame-rate cap every frame takes the cap's time, so a cost shows in the busy part: the game's update (the printed one is already less the limiter's
wait), its drawing, the video calls and the present less the swap. Means over the level's half seconds (the first ten and the last two left out)."""
import os
import re
import statistics
import sys
from pathlib import Path

RIG = Path(os.environ.get("OT_TEST_INSTALL", "/mnt/c/VSCode/THPS2/opentony-test")).parent / "diagtest" / "keep"
SPLIT = re.compile(r"video: frame split ([\d.]+) ms \| game update ([\d.]+) \(frame limiter wait ([\d.]+)\), game drawing ([\d.]+) \| video calls ([\d.]+).* \| present ([\d.]+) \(swap ([\d.]+)")
for label in sys.argv[1:]:
    rows = [[float(x) for x in m.groups()] for line in (RIG / label / "run.txt").read_text(errors="replace").splitlines() if (m := SPLIT.match(line))][10:-2]
    if not rows:
        print(f"{label}: no frame split lines (OT_FPS=log or OT_DIAG=1)")
        continue
    mean = lambda k: statistics.mean(r[k] for r in rows)
    busy = statistics.mean(r[1] + r[3] + r[4] + r[5] - r[6] for r in rows)
    print(f"{label}: {len(rows)} half seconds, frame {mean(0):.3f} ms, busy {busy:.3f} (update {mean(1):.3f}, drawing {mean(3):.3f}, video calls {mean(4):.3f}, "
          f"present less swap {mean(5) - mean(6):.3f}), limiter wait {mean(2):.3f}")
