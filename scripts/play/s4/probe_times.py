"""Stats S4: what the S1 probe's log says the motion times were, to compare with the collector's line for the same run.
python scripts/play/s4/probe_times.py build/m12/replay/s1single/output.txt
The probe prints an `S` line when a skater word changes (with `sim`, the game clock in 1/60 s ticks): each stretch between two lines goes to what the first one
shows (S4's rule: air 1/2/3/6, grind 4, wall 5, lip 8, manual 0 with manual 1/2; a bailing line is none of them). Only the first level loop (until sim goes back)
of the log is summed, and nothing after the status leaves 0 (the end screens)."""
import re
import sys

KIND = {1: "air", 2: "air", 3: "air", 6: "air", 4: "grind", 5: "wall", 8: "lip"}
rows = []
status = 0
for line in open(sys.argv[1], errors="replace"):
    if not line.startswith("s1: poll"):
        continue
    g = re.search(r" G exit (\d+) status (\d+)", line)
    if g:
        status = int(g.group(2)) if int(g.group(1)) == 0 else 99
    m = re.search(r"sim (\d+) S state (\d+) .*?manual (\d+) bailing (\d+)", line)
    if not m:
        continue
    sim, state, manual, bailing = (int(m.group(i)) for i in range(1, 5))
    if rows and sim < rows[-1][0]:
        break
    rows.append((sim, state, manual, bailing, status))
totals, longest = {}, {}
streak, streak_ticks = None, 0
for (sim, state, manual, bailing, st), nxt in zip(rows, rows[1:]):
    if st != 0:
        break
    kind = None if bailing else KIND.get(state, "manual" if state == 0 and manual in (1, 2) else "ground")
    d = nxt[0] - sim
    totals[kind] = totals.get(kind, 0) + d
    if kind == streak:
        streak_ticks += d
    else:
        streak, streak_ticks = kind, d
    longest[kind] = max(longest.get(kind, 0), streak_ticks)
for k in ("air", "grind", "manual", "wall", "lip"):
    print(f"{k}_ms {round(totals.get(k, 0) * 1000 / 60)}  longest {round(longest.get(k, 0) * 1000 / 60)}")
