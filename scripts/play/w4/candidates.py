"""Weather W4: contact sheets of the textures that might be light sources, to pick the built-in list (src/hal/sdl/lit_textures.h) and a player's overrides by eye.

python scripts/play/w4/candidates.py DUMPDIR OUTDIR     DUMPDIR: Data/TextureDump of a Debug-mode install (index.tsv and <key>.png)
  -> OUTDIR/cands.json (key, tags, score) and OUTDIR/cand_N.png, 50 a sheet (10 across, the index yellow in each cell's corner), sorted by the lowest level tag.
The score (litscore.py: bright texels' share, dark share, warm tint) finds candidates only: outside New York it picks coins, wood and graffiti. `litscore.py DUMPDIR TAG` lists
what the strict rule would call lit in one run's textures (pc-L3 = New York, PC set; psx-L3 = PlayStation set).
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import litscore as L

dump, out = Path(sys.argv[1]), Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
rows = [line.split("\t") for line in (dump / "index.tsv").read_text().splitlines() if not line.startswith("#")]
seen = {}
for r in rows:
    if (r[9].startswith("pc-L") or r[9].startswith("psx-L")) and r[5] in ("world", "both", "unknown"):
        seen.setdefault(r[0], set()).add(r[9])
cands = []
for key, tags in seen.items():
    w, h, px = L.read_png(dump / (key + ".png"))
    sc = L.score(px)
    share, dark, tint, sat = sc
    if (tint >= 15 or sat >= 50) and 0.03 <= share <= 0.95 and (dark >= 0.05 or share >= 0.3):
        cands.append((key, sorted(tags), sc))
cands.sort(key=lambda t: (min(int(x.split("-L")[1]) for x in t[1]), t[0]))
(out / "cands.json").write_text(json.dumps(cands))
for n in range(0, len(cands), 50):
    L.sheet(dump, [t[0] for t in cands[n:n + 50]], out / f"cand_{n // 50}.png", cols=10, start=n)
print(len(seen), "world textures,", len(cands), "candidates")
