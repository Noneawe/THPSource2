"""goal.py FIRST_SEED COUNT: the Hangar's career run with trick-heavy random keys, the stats collector on, to get the High Score goal headless (Stats S12).

The keys to the Hangar are boot-career-hangar's (Enter at polls 500..1100). From poll 1300 to 8900 (the run's two minutes): forward held, then ollies with flips,
grabs and spins in the air, manuals, grind presses: no pause or menu keys. Keys as scripts/play/m12/fuzz_career.py (Space ollie, V grind, C grab, B flip, numpad
spins). Each seed's stats file is build/s12/sSEED/stats.tsv; a line per seed prints its visit's goals and tricks. WALL=SECONDS ends a hang (default 900)."""
import os
import random
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, os.path.expanduser("~/THPSource2"))
from tony import standalone_boot as sb  # noqa: E402
from tony import standalone_warehouse as sw  # noqa: E402

first = int(sys.argv[1]) if len(sys.argv) > 1 else 1
count = int(sys.argv[2]) if len(sys.argv) > 2 else 1
root = Path(os.path.expanduser("~/THPSource2/build/s12"))
DIK = {"up": 0xC8, "down": 0xD0, "left": 0xCB, "right": 0xCD, "enter": 0x1C, "space": 0x39, "v": 0x2F, "c": 0x2E, "b": 0x30, "pad7": 0x47, "pad9": 0x49,
       "pad1": 0x4F, "pad3": 0x51}
wall = int(os.environ.get("WALL", "900"))
for seed in range(first, first + count):
    rng = random.Random(seed * 7919 + 11)
    keys = [{"poll": p, "key": DIK["enter"], "hold": 5} for p in (500, 600, 700, 800, 900, 1000, 1100)]
    at = 1300
    while at < 8900:
        r = rng.random()
        if r < 0.55:   # an air line: push on, ollie, then flips and grabs with a spin
            keys.append({"poll": at, "key": DIK["up"], "hold": 30})
            keys.append({"poll": at + 20, "key": DIK["space"], "hold": rng.randrange(4, 12)})
            t = at + 30
            spin = rng.choice(["left", "right", "pad7", "pad9", None])
            if spin:
                keys.append({"poll": t, "key": DIK[spin], "hold": rng.randrange(10, 30)})
            for _ in range(rng.randrange(1, 4)):
                keys.append({"poll": t, "key": DIK[rng.choice(["b", "c", "b", "c", "v"])], "hold": rng.randrange(2, 8)})
                if rng.random() < 0.5:
                    keys.append({"poll": t, "key": DIK[rng.choice(["up", "down", "left", "right"])], "hold": 3})
                t += rng.randrange(5, 12)
            at = t + rng.randrange(10, 30)
        elif r < 0.75:   # a manual: up then down, then flips in it
            keys.append({"poll": at, "key": DIK["up"], "hold": 2})
            keys.append({"poll": at + 3, "key": DIK["down"], "hold": 2})
            t = at + 10
            for _ in range(rng.randrange(1, 3)):
                keys.append({"poll": t, "key": DIK[rng.choice(["b", "c"])], "hold": 2})
                t += 12
            at = t + 10
        else:   # turn
            keys.append({"poll": at, "key": DIK[rng.choice(["left", "right"])], "hold": rng.randrange(6, 40)})
            at += rng.randrange(10, 40)
    keys.sort(key=lambda k: k["poll"])
    d = root / f"s{seed}"
    d.mkdir(parents=True, exist_ok=True)
    stats = d / "stats.tsv"
    stats.unlink(missing_ok=True)
    document = {"name": f"s12goal{seed}", "deliveries": 2 * 9300 + 4000, "every": 2000, "keys": keys, "masks": []}
    extra = {"OT_STATS_FILE": sw._wine_z_path(stats)}
    try:
        finished, text = sb.run_standalone(f"s12-goal{seed}", document, extra=extra)
    except subprocess.TimeoutExpired:
        finished, text = False, "TIMEOUT\n"
    (d / "output.txt").write_text(text)
    lines = stats.read_text().splitlines() if stats.exists() else []
    goals = [ln for ln in lines if ln.startswith("record\t") and "\tgoal\t" in ln]
    visits = [ln.split("\t") for ln in lines if ln.startswith("visit\t")]
    last = visits[-1] if visits else []
    print(f"seed {seed}: finished={finished} visit={'/'.join(last[3:6]) if last else '-'} {[c for c in last[10:] if c.startswith(('tricks', 'bails', 'goals', 'special'))]}"
          f" goals={[g.split(chr(9))[3:5] for g in goals]} {sw.fatal_line(text)[:160]}", flush=True)
