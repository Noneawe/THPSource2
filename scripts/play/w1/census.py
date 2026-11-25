"""Weather W1 step 4: per level, the numbers of one frame (default 49) of build/w1/L<n>/probe.txt: sky and fog words, sky models, draws, the mean and spread of the world's
vertex colours (first vertex of each draw; as drawn, so fogged ones are included: the near ones, rhw above 0.15, are in a second column)."""
import math
import sys
sys.argv = sys.argv[:1] + sys.argv[1:]
FRAME = int(sys.argv[1]) if len(sys.argv) > 1 else 49
src = open(__file__.replace("census.py", "analyze.py")).read().replace("\nmain()\n", "\n")
ns = {}
exec(compile(src, "analyze", "exec"), ns)
parse, classify = ns["parse"], ns["classify"]
NAMES = ["Hangar", "School II", "Marseille", "New York City", "Venice Beach", "Skate Street", "Philadelphia", "The Bullring", "Chopper Drop", "Skatepark Heaven", "Downhill Jam", "Skate Park", "Warehouse"]


def stats(values):
    n = len(values)
    if n == 0:
        return "-"
    m = [sum(v[i] for v in values) / n for i in range(3)]
    sd = [math.sqrt(sum((v[i] - m[i]) ** 2 for v in values) / n) for i in range(3)]
    luma = [0.299 * v[0] + 0.587 * v[1] + 0.114 * v[2] for v in values]
    ml = sum(luma) / n
    sl = math.sqrt(sum((x - ml) ** 2 for x in luma) / n)
    return f"rgb {m[0]:3.0f},{m[1]:3.0f},{m[2]:3.0f} luma {ml:3.0f}±{sl:2.0f}"


for n in range(13):
    frames = parse(f"build/w1/L{n}/probe.txt")
    fr = frames[FRAME]
    allc, near, sky = [], [], []
    bg = 0
    for d in fr["draws"]:
        gen = (int(d["cmd"], 16) & 0xfc) == 0xb0
        if not gen or d["flat"] == "1":
            continue
        fl = int(d["fl"], 16)
        c = classify(fr, d["packet"])
        if c in ("model", "super_item"):
            continue
        col = int(d["c0"], 16)
        rgb = ((col >> 16) & 255, (col >> 8) & 255, col & 255)
        if fl >> 31:
            sky.append(rgb)
            bg += c == "background"
        else:
            allc.append(rgb)
            if float(d["rhw"].split("..")[1]) > 0.15:
                near.append(rgb)
    e = fr["e"].split()
    kv = dict(p.split("=") for p in e[2:] if "=" in p)
    print(f"{n:2} {NAMES[n]:16} sky {kv['clear']} fog {kv['fog']} | world draws {len(allc):5} sky-class {len(sky):3} (bg models {bg:3}) | colours all: {stats(allc)} | near: {stats(near)}")
