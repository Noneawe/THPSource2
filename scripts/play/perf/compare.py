"""Averages of the heavy half-seconds of perf/run.py runs: python scripts/play/perf/compare.py TAG [TAG ...] [--draws 3000]
A half second is heavy when the game drew at least that many draws a frame; prints the mean of its `frame split` parts (update less the limiter, drawing, video calls, present)."""
import os
import re
import sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
floor = int(sys.argv[sys.argv.index("--draws") + 1]) if "--draws" in sys.argv else 3000
args = [a for a in args if a != str(floor)]
for tag in args:
    lines = open(os.path.expanduser(f"~/THPSource2/build/perf/{tag}/run.txt"), errors="replace").read().splitlines()
    rows, draws = [], 0
    for line in lines:
        m = re.match(r"video: fps \d+ .*per frame: (\d+) draws", line)
        if m:
            draws = int(m.group(1))
        m = re.match(r"video: frame split ([\d.]+) ms \| game update ([\d.]+) \(frame limiter wait ([\d.]+)\), game drawing ([\d.]+) \| video calls ([\d.]+).* \| present ([\d.]+)", line)
        if m and draws >= floor:
            rows.append([float(x) for x in m.groups()])
    if rows:
        names = ["frame", "update", "wait", "drawing", "video calls", "present"]
        print(f"{tag}: {len(rows)} heavy half seconds: " + ", ".join(f"{n} {sum(r[i] for r in rows) / len(rows):.2f}" for i, n in enumerate(names)))
    else:
        print(tag, "no heavy half seconds")
