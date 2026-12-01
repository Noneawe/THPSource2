"""Stats S5: what the S1 probe's log says the landed lines were, to compare with the collector's `trick` and `record` lines for the same run.
python scripts/play/s5/probe_tricks.py build/m12/replay/s1single/output.txt [STATS_TSV]
The probe prints an `S` line when a skater word changes and, when the stack's count changes, the entries in memory up to the larger of the old and new
count. A landing is an `S` line whose landed counter (+0x172) grew by n: its line is the n entries printed there when the count is 0 (the memory), else
the entries printed before (a new line already began). Only the first level loop of the log is read. With STATS_TSV, the first visit of that file is
printed beside it and the differences named."""
import re
import sys
from collections import OrderedDict

ENTRY = re.compile(r"\[(\d+) ([0-9a-f]{8}) '(.*?)' pts (-?\d+) kind (-?\d+) sw (-?\d+)")


def probe(path):
    lines = [l.rstrip("\n") for l in open(path, errors="replace")]
    tricks = OrderedDict()   # lower name -> [name, landed, switched]
    gaps = OrderedDict()
    out = {"lines_landed": 0, "gaps": 0, "switch": 0, "perfect": 0, "sloppy": 0, "tricks": 0, "bails": 0}
    longest, best, best_text = 0, 0, ""
    memory = []        # the latest entries printed
    prev = None        # the last S line's words
    started = False
    i = 0
    while i < len(lines):
        line = lines[i]
        i += 1
        if "NEWSKATER" in line:
            if started:
                break
            continue
        m = re.match(r"s1: poll \d+ ms [\d.]+ sim (\d+) S (.*)", line)
        if not m:
            continue
        started = True
        words = dict(re.findall(r"(\w+) (-?\d+)", m.group(2)))
        words = {k: int(v) for k, v in words.items()}
        printed = None
        best_line = None
        while i < len(lines) and lines[i].startswith("s1:   "):
            if lines[i].startswith("s1:   stack"):
                printed = [(e[2], int(e[4]), int(e[5]) != 0) for e in ENTRY.findall(lines[i])]
            elif lines[i].startswith("s1:   best"):
                best_line = lines[i]
            i += 1
        if prev is not None:
            grow = words["landed"] - prev["landed"]
            if grow < 0:
                grow = words["landed"]
            out["tricks"] += grow
            b = words["bailed"] - prev["bailed"]
            out["bails"] += b if b >= 0 else words["bailed"]
            if grow > 0:
                source = printed if (words["stack"] == 0 and printed is not None) else memory
                line_entries = source[:grow]
                out["lines_landed"] += 1
                n_tricks = 0
                for name, kind, sw in line_entries:
                    if kind == 2:
                        out["gaps"] += 1
                        g = gaps.setdefault(name.lower(), [name, 0])
                        g[1] += 1
                        continue
                    n_tricks += 1
                    out["switch"] += 1 if sw else 0
                    t = tricks.setdefault(name.lower(), [name, 0, 0])
                    t[1] += 1
                    t[2] += 1 if sw else 0
                longest = max(longest, n_tricks)
            if words["perf"] and not prev["perf"]:
                out["perfect"] += 1
            if words["slop"] and not prev["slop"]:
                out["sloppy"] += 1
        if printed is not None:
            memory = printed
        if best_line is not None and words["best"] > best:
            best = words["best"]
            parts = re.findall(r"'(.*?)'", best_line)
            best_text = f"{words['bestn']} tricks: " + " ".join(p for p in parts if p)
        prev = words
    return out, tricks, gaps, longest, best, best_text


def first_visit(tsv):
    visit_id, counters, tricks, records = None, {}, {}, {}
    for line in open(tsv, encoding="utf-8"):
        f = line.rstrip("\n").split("\t")
        if f[0] == "visit":
            if visit_id is None or f[1] == visit_id:
                visit_id = f[1]
                counters = dict(kv.split("=", 1) for kv in f[10:] if "=" in kv)
                tricks, records = {}, {}
            elif visit_id is not None and f[1] != visit_id:
                break
        elif f[0] == "trick" and f[1] == visit_id:
            tricks[f[2].lower()] = (f[2], int(f[3]), int(f[4]))
        elif f[0] == "record" and f[1] == visit_id:
            records.setdefault(f[2], []).append((int(f[3]), f[4] if len(f) > 4 else ""))
    return counters, tricks, records


out, tricks, gaps, longest, best, best_text = probe(sys.argv[1])
print("probe:", " ".join(f"{k}={v}" for k, v in out.items()), f"longest_line={longest}", f"best_combo={best}")
print("probe best text:", best_text)
for key, (name, landed, sw) in tricks.items():
    print(f"  trick {name!r} {landed} switch {sw}")
for key, (name, times) in gaps.items():
    print(f"  gap {name!r} {times}")
if len(sys.argv) > 2:
    counters, ctricks, records = first_visit(sys.argv[2])
    diffs = []
    for k, v in out.items():
        if int(counters.get(k, -1)) != v:
            diffs.append(f"{k}: probe {v} file {counters.get(k)}")
    for key, (name, landed, sw) in tricks.items():
        got = ctricks.get(key)
        if not got or got[1] != landed or got[2] != sw:
            diffs.append(f"trick {name}: probe {landed}/{sw} file {got}")
    for key in ctricks:
        if key not in tricks:
            diffs.append(f"trick {ctricks[key][0]}: only in the file")
    ll = records.get("longest_line", [(0, "")])[0][0]
    if ll != longest:
        diffs.append(f"longest_line: probe {longest} file {ll}")
    bc = records.get("best_combo", [(0, "")])[0]
    if bc[0] != best:
        diffs.append(f"best_combo: probe {best} file {bc[0]}")
    print("file best text: ", bc[1])
    print("file:", len(ctricks), "tricks;", "DIFFERENCES:" if diffs else "the same as the probe")
    for d in diffs:
        print("  " + d)
