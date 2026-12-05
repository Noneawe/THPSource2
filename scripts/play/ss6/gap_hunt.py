"""gap_hunt.py FIRST_SEED COUNT [POLLS]: a two-minute Gap Hunt on the Hangar headless (ss2/shot.py's launch), player one on the keyboard with s12/goal.py's trick-heavy
random keys, player two idle on the second pad: an attempt to land a gap in a split level, so the Gap Hunt counter is seen live. Each seed's output is
build/ss6/sSEED/output.txt; a line per seed prints the round's line (player one's gaps first) and any gap names the trace saw."""
import os
import random
import subprocess
import sys
from pathlib import Path

ROOT = Path(os.path.expanduser("~/THPSource2"))
first = int(sys.argv[1]) if len(sys.argv) > 1 else 1
count = int(sys.argv[2]) if len(sys.argv) > 2 else 1
polls = int(sys.argv[3]) if len(sys.argv) > 3 else 4300
DIK = {"up": 0xC8, "down": 0xD0, "left": 0xCB, "right": 0xCD, "space": 0x39, "v": 0x2F, "c": 0x2E, "b": 0x30, "pad7": 0x47, "pad9": 0x49}
for seed in range(first, first + count):
    rng = random.Random(seed * 7919 + 11)
    events = []   # (poll, line)

    def press(at, key, hold):
        events.append((at, f"key down {DIK[key]:x}"))
        events.append((at + hold, f"key up {DIK[key]:x}"))

    at = 300
    while at < polls - 400:
        r = rng.random()
        if r < 0.55:
            press(at, "up", 30)
            press(at + 20, "space", rng.randrange(4, 12))
            t = at + 30
            spin = rng.choice(["left", "right", "pad7", "pad9", None])
            if spin:
                press(t, spin, rng.randrange(10, 30))
            for _ in range(rng.randrange(1, 4)):
                press(t, rng.choice(["b", "c", "b", "c", "v"]), rng.randrange(2, 8))
                t += rng.randrange(5, 12)
            at = t + rng.randrange(10, 30)
        elif r < 0.75:
            press(at, "up", 2)
            press(at + 3, "down", 2)
            t = at + 10
            for _ in range(rng.randrange(1, 3)):
                press(t, rng.choice(["b", "c"]), 2)
                t += 12
            at = t + 10
        else:
            press(at, rng.choice(["left", "right"]), rng.randrange(6, 40))
            at += rng.randrange(10, 40)
    events.append((polls - 200, "key down 1c"))   # Enter past GAME OVER: the end menu
    events.append((polls - 195, "key up 1c"))
    events.sort(key=lambda e: e[0])
    d = ROOT / "build" / "ss6" / f"s{seed}"
    d.mkdir(parents=True, exist_ok=True)
    script = d / "input.txt"
    script.write_text("".join(f"{p} {line}\n" for p, line in events))
    result = d / "rounds.txt"
    result.unlink(missing_ok=True)
    wine = subprocess.run(["winepath", "-w", str(script)], capture_output=True, text=True).stdout.strip()
    wres = subprocess.run(["winepath", "-w", str(result)], capture_output=True, text=True).stdout.strip()
    cmd = [str(ROOT / ".tools/venv/bin/python"), str(ROOT / "scripts/play/ss2/shot.py"), f"gap{seed}", "0", str(polls), "99999",
           "OT_SPLIT_SCREEN=mode=gaps,layout=stack,p2=1:0,time=2", "OT_P1_INPUT=keyboard", "OT_P2_INPUT=pad2", f"OT_INPUT_LOG={wine}", f"OT_SPLIT_RESULT={wres}"]
    out = subprocess.run(cmd, capture_output=True, text=True).stdout
    text = (ROOT / "build" / "ss2" / f"gap{seed}" / "output.txt").read_text(errors="replace") if (ROOT / "build" / "ss2" / f"gap{seed}" / "output.txt").exists() else ""
    (d / "output.txt").write_text(text)
    rounds = [ln for ln in text.splitlines() if ln.startswith("split: round")]
    print(f"seed {seed}: {rounds} file={result.read_text().strip() if result.exists() else '-'} | {out.strip().splitlines()[-1] if out.strip() else ''}", flush=True)
