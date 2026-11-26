"""Stats S3: the S1 scenario (a scripted Warehouse run at 30, 60 or 120) with the collector on: OT_STATS_FILE = build/s3/NAME_RATE.tsv, the run output in build/s3/NAME_RATE.txt.
python scripts/play/s3/scenario.py RATE NAME TICKS EVENTS [poll:key:hold ...]
EVENTS: "buttons:start_tick:len_tick;..." in game ticks (1/60 s) from the scenario start, buttons joined by + (capture.ACTION_MASKS: up, cross, square, triangle, start ...).
Menu keys (tony/session_scenarios.py KEYS: enter, esc, up, down ...) go by input poll: the actions count physics frames, which stop while paused, so a pause is left
with a key (Enter on Continue). Output: build/s1/NAME_RATE.txt (the run's stdout)."""
import os
import sys
from pathlib import Path

sys.path.insert(0, os.path.expanduser("~/THPSource2"))
from tony import capture  # noqa: E402
from tony import standalone_boot as sb  # noqa: E402
from tony import standalone_warehouse as sw  # noqa: E402
from tony.levels import LEVEL_NAMES  # noqa: E402

rate, name, total, events = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
keys = [{"poll": int(a.split(":")[0]), "key": a.split(":")[1], "hold": int(a.split(":")[2])} for a in sys.argv[5:]]
k = {"30": 2, "60": 1, "120": 1}[rate]   # ticks per frame of the scenario's action lines (120 keeps 60's frames: the scenario counts frames)
root = Path(os.path.expanduser("~/THPSource2/build/s3")); root.mkdir(parents=True, exist_ok=True)
spec = root / f"{name}_{rate}.scn"; cap = root / f"{name}_{rate}.otcap"
lines = [f"level {LEVEL_NAMES['warehouse']}", f"frames {total // k}", f"sha256 {capture.SUPPORTED_BUILD_SHA256}"]
for ev in events.split(";"):
    if not ev:
        continue
    buttons, start, length = ev.split(":")
    mask = 0
    for b in buttons.split("+"):
        mask |= capture.ACTION_MASKS[b]
    lines.append(f"action 0x{mask:x} {int(start) // k} {max(1, int(length) // k)}")
spec.write_text("\n".join(lines) + "\n")
cap.unlink(missing_ok=True)
(root / f"{name}_{rate}.tsv").unlink(missing_ok=True)
extra = {"OT_SCENARIO": sw._wine_z_path(spec), "OT_SCENARIO_OUT": sw._wine_z_path(cap), "OT_FRAME_RATE": "" if rate == "30" else rate, "OT_STATS_FILE": sw._wine_z_path(root / f"{name}_{rate}.tsv")}
extra.update({key[4:]: v for key, v in os.environ.items() if key.startswith("XTR_")})
doc = {"name": f"s3-{name}-{rate}", "deliveries": total * 2 + 4000, "every": 2, "keys": keys, "masks": []}
fin, text = sb.run_standalone(f"s3-{name}-{rate}", doc, extra=extra)
(root / f"{name}_{rate}.txt").write_text(text)
print(rate, name, sum(1 for line in text.splitlines() if line.startswith("options: stats")), "stats line", "finished" if fin else "NOT FINISHED", sw.fatal_line(text)[:200])
