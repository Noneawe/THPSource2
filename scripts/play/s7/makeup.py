"""makeup.py OUT one|many: a made-up stats.tsv (one visit, or 60 over six levels and four skaters, an Air Junkie with a Nemesis)."""
import random
import sys
from pathlib import Path

out, kind = sys.argv[1], sys.argv[2]
random.seed(7)
levels = [(0,"Hangar"),(1,"School II"),(2,"Marseille"),(3,"New York City"),(4,"Venice Beach"),(6,"Philadelphia")]
skaters = [(0,"Tony Hawk"),(2,"Steve Caballero"),(9,"Andrew Reynolds"),(5,"Rodney Mullen")]
tricks = ["kickflip","50-50","BS Boardslide","manual","Indy","heelflip","nose manual","Crooked"]
lines = ["# THPSource2 stats v1"]
n = 1 if kind == "one" else 60
for i in range(n):
    lv = levels[0] if kind == "one" else random.choice(levels[:3] if i % 3 else levels)
    sk = skaters[0] if kind == "one" else random.choices(skaters, [6,2,1,1])[0]
    ms = 95000 if kind == "one" else random.randint(60000, 240000)
    air = int(ms * random.uniform(0.33, 0.45)); grind = int(ms * 0.06); man = int(ms * 0.03); wall = int(ms * 0.004)
    bails = random.randint(0, 3) + (4 if lv[0] == 2 else 0)
    tr = random.randint(10, 60)
    sess = 1796100000 + (i // 4) * 3600
    vid = sess * 10000 + i % 4
    day = 25 + i // 20
    c = {"air_ms": air, "grind_ms": grind, "manual_ms": man, "wall_ms": wall, "lip_ms": 0, "bails": bails, "tricks": tr, "dist": int(ms / 1000 * 600),
         "grind_dist": int(grind / 1000 * 900), "lines_landed": tr // 3, "perfect": tr // 6, "sloppy": 1, "switch": tr // 8, "gaps": 1, "session": sess}
    lines.append("\t".join(["visit", str(vid), f"2026-11-{day:02d} 2{i%4}:1{i%6}:00", "single", str(lv[0]), lv[1], str(sk[0]), sk[1], "0", f"{ms/1000:.3f}"] +
                           [f"{k}={v}" for k, v in sorted(c.items())]))
    for t in random.sample(tricks, 4):
        lines.append(f"trick\t{vid}\t{t}\t{random.randint(1,9)}\t0")
    lines.append(f"record\t{vid}\ttop_speed\t{random.randint(1900,2200)}")
    lines.append(f"record\t{vid}\tgap\t1\tKicker Gap")
Path(out).write_text("\n".join(lines) + "\n")
