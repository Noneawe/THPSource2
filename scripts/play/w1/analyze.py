"""Weather W1: classify the draws of a probe.txt by the scope that allocated their packet, and print what each class looks like.

python scripts/play/w1/analyze.py build/w1/TAG/probe.txt [FRAME ...]   (default: the last frame with a world)
"""
import re
import sys
from collections import Counter, defaultdict

KV = re.compile(r"(\w+)=([^\s]+)")


def parse(path):
    frames = defaultdict(lambda: {"scopes": [], "draws": [], "views": [], "e": None})
    pending = []   # scopes between presents
    stack = []
    for line in open(path):
        t = line.split()
        if not t:
            continue
        k = t[0]
        if k == "S+":
            stack.append((t[1], int(t[2], 16), line))
        elif k == "S-":
            name, start, _ = stack.pop()
            pending.append((name, start, int(t[3], 16), len(stack)))
        elif k == "E":
            f = int(t[1][2:])
            frames[f]["e"] = line.strip()
            frames[f]["scopes"] = pending
            pending = []
        elif k == "D":
            f = int(t[1][2:])
            d = {"packet": int(t[2], 16)}
            d.update({a: b for a, b in KV.findall(line)})
            d["line"] = line.strip()
            frames[f]["draws"].append(d)
        elif k == "V":
            frames[int(t[1][2:])]["views"].append(line.strip())
    return frames


def classify(frame, packet):
    best = None
    for name, a, b, depth in frame["scopes"]:
        if a <= packet < b and (best is None or (b - a) < (best[2] - best[1])):
            best = (name, a, b)
    return best[0] if best else "other"


def main():
    frames = parse(sys.argv[1])
    wanted = [int(x) for x in sys.argv[2:]] or [max(f for f, v in frames.items() if v["draws"])]
    for f in wanted:
        fr = frames[f]
        print(f"=== frame {f}: {len(fr['draws'])} draws; {fr['e']}")
        print("scopes:", [(n, f"{a:08x}", f"{(b - a) // 0x6c if b > a else 0}slots") for n, a, b, dep in fr["scopes"] if b > a])
        print("views:", fr["views"])
        cls = Counter()
        seq = []
        for d in fr["draws"]:
            c = classify(fr, d["packet"])
            kind = "gen" if (int(d["cmd"], 16) & 0xfc) == 0xb0 else "psx"
            d["class"] = f"{c}/{kind}"
            cls[d["class"]] += 1
            if not seq or seq[-1][0] != d["class"]:
                seq.append([d["class"], 0])
            seq[-1][1] += 1
        print("classes:", dict(cls))
        print("order:", " ".join(f"{c}x{n}" for c, n in seq))
        by = defaultdict(list)
        for d in fr["draws"]:
            by[d["class"]].append(d)
        for c, ds in sorted(by.items()):
            print(f"-- {c}: {len(ds)}")
            for key in ("fl", "tf", "st", "bl"):
                print(f"   {key}:", dict(Counter(d[key] for d in ds).most_common(8)))
            zs = [tuple(map(float, d["z"].split(".."))) for d in ds]
            rs = [tuple(map(float, d["rhw"].split(".."))) for d in ds]
            print(f"   z {min(a for a, b in zs):.4f}..{max(b for a, b in zs):.4f}  rhw {min(a for a, b in rs):.5f}..{max(b for a, b in rs):.5f}  flat={Counter(d['flat'] for d in ds)}")


main()
