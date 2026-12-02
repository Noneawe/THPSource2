"""PLAY's career headless (not a quick start): python scripts/play/qs/career.py NAME DELIVERIES SCORE KEYS

The real menus with OT_UNLOCK=levels: ENTERS (default 5) Enter presses from poll 500, every 100 polls, then KEYS (a comma list: right,right) 30 polls apart, then
Enter twice and every 300 polls after. ENTERS=4 puts KEYS on the level select's globe: right,right is Marseille, and Enter there starts its career contest.
SCORE is OT_COMPETITION_TEST (each heat's trick score, "" for none). Writes build/qs/NAME/run.txt and highscores.tsv and prints the challenge: and scores: lines."""
import os as _os; _os.makedirs(_os.path.expanduser("~/THPSource2/build/qs"), exist_ok=True)  # outputs stay in build/
import os
import sys
from pathlib import Path
sys.path.insert(0, os.path.expanduser("~/THPSource2"))
from tony import standalone_boot as sb  # noqa: E402
from tony import standalone_warehouse as sw  # noqa: E402
name, deliveries, score, pre = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4]
out = Path(os.path.expanduser("~/THPSource2/build/qs")) / name
out.mkdir(parents=True, exist_ok=True)
scores = out / "highscores.tsv"
scores.unlink(missing_ok=True)
n = int(os.environ.get("ENTERS", "5"))
keys = [{"poll": 500 + 100 * i, "key": "enter", "hold": 5} for i in range(n)]
at = 500 + 100 * (n - 1) + 40
for k in [x for x in pre.split(",") if x]:
    keys.append({"poll": at, "key": k, "hold": 5}); at += 30
keys.append({"poll": at + 30, "key": "enter", "hold": 5})
keys.append({"poll": at + 130, "key": "enter", "hold": 5})
for p in range(at + 500, 60000, 300):
    keys.append({"poll": p, "key": "enter", "hold": 2})
env = {"OT_UNLOCK": "levels", "OT_SCORES_FILE": sw._wine_z_path(scores), "OT_INITIALS": "CAR"}
if score:
    env["OT_COMPETITION_TEST"] = score
document = {"name": name, "deliveries": deliveries, "every": 2, "keys": keys, "masks": []}
finished, text = sb.run_standalone(f"car-{name}", document, extra=env)
(out / "run.txt").write_text(text)
for line in text.splitlines():
    if line.startswith(("challenge:", "scores:")) or "FATAL" in line or line.startswith("CRASH") or "level" in line.lower()[:40]:
        print(line[:300])
print(f"finished={finished} stop={sw.fatal_line(text)[:300]}")
if scores.exists():
    print(scores.read_text())
