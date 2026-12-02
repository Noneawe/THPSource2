"""Weather W1 step 3: check the pixel -> world formulas on a recorded run (build/w1/TAG: probe.txt's E lines and the .otvh streams).

python scripts/play/w1/unproject.py TAG FRAME_A FRAME_B

A world vertex of frame A (x, y, rhw of a draw whose rhw is not 1) is taken to the world with frame A's camera and projected with frame B's; the static level
must land on a vertex of frame B. The formulas (view = the record at 0x005620e0, edges = the record at 0x00563a38; R = nine shorts at view +0x74, row major, 4096 = 1):
    Z = f / rhw    X = (x - cx) / rhw    Y = (y - cy) / rhw          f = edges[7], cx = edges[8], cy = edges[9]   (halves at +0xe, +0x10, +0x12)
    world = cam + (R / 4096)^-1 (X, Y, Z)       cam = words at view +4, +8, +0xc   (the INVERSE: the shorts are not exactly orthonormal, rows are off by up to 0.15 %,
                                                 and the transpose leaves a 0.27 % depth and 0.3 px error; with the inverse the check below is exact)
    x = cx + f X / Z    y = cy + f Y / Z    rhw = f / Z                  with p_view = (R / 4096)(world - cam)
"""
import os
import struct
import sys
from collections import defaultdict

TAG, FA, FB = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
D = os.path.expanduser(f"~/THPSource2/build/w1/{TAG}")


def cameras():
    out = {}
    for line in open(f"{D}/probe.txt"):
        if line.startswith("E ") and "cam=" in line:
            kv = dict(p.split("=", 1) for p in line.split()[1:] if "=" in p)
            f = int(kv["f"])
            out[f] = {
                "cam": [int(v) for v in kv["cam"].split(",")],
                "R": [int(v) / 4096.0 for v in kv["R"].split(",")],
                "edges": [int(v) for v in kv["edges"].split(",")],
                "scr": kv["scr"],
            }
    return out


def vertices(frame):
    data = open(f"{D}/frame_{frame:05d}.otvh", "rb").read()
    magic, version, number, records = struct.unpack_from("<4sIII", data, 0)
    assert magic == b"OTVH"
    at = 16
    out = []
    for _ in range(records):
        kind, size = data[at], struct.unpack_from("<I", data, at + 4)[0]
        payload = data[at + 8:at + 8 + size]
        at += 8 + size
        if kind != 1:
            continue
        topology, count = struct.unpack_from("<II", payload, 16)
        for k in range(count):
            x, y, z, rhw, color, specular, u, v = struct.unpack_from("<4f2I2f", payload, 24 + 32 * k)
            out.append((x, y, z, rhw, color))
    return out


def inverse(m):
    a, b, c, d, e, f, g, h, i = m
    det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    return [(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det,
            (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
            (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det]


def to_world(cam, x, y, rhw):
    f, cx, cy = cam["edges"][7], cam["edges"][8], cam["edges"][9]
    view = ((x - cx) / rhw, (y - cy) / rhw, f / rhw)
    Ri = cam.setdefault("Ri", inverse(cam["R"]))
    return tuple(cam["cam"][c] + sum(Ri[c * 3 + r] * view[r] for r in range(3)) for c in range(3))


def project(cam, world):
    R = cam["R"]
    rel = [world[c] - cam["cam"][c] for c in range(3)]
    view = [sum(R[r * 3 + c] * rel[c] for c in range(3)) for r in range(3)]
    if view[2] <= 1e-6:
        return None
    f, cx, cy = cam["edges"][7], cam["edges"][8], cam["edges"][9]
    return cx + f * view[0] / view[2], cy + f * view[1] / view[2], f / view[2]


cams = cameras()
a, b = cams[FA], cams[FB]
print(f"frame {FA}: cam {a['cam']} edges {a['edges']} scr {a['scr']}")
print(f"frame {FB}: cam {b['cam']} edges {b['edges']} scr {b['scr']}")
vb = vertices(FB)
grid = defaultdict(list)
for x, y, z, rhw, c in vb:
    if rhw != 1.0:
        grid[(int(x // 2), int(y // 2))].append((x, y, rhw))
tested = matched = 0
errors = []
for x, y, z, rhw, c in vertices(FA):
    if rhw == 1.0 or rhw > 0.2:   # the 2D layer; and near things (the skater moves)
        continue
    p = project(b, to_world(a, x, y, rhw))
    if p is None or not (2 <= p[0] < b["edges"][0] - 2 and 2 <= p[1] < b["edges"][1] - 2):
        continue
    tested += 1
    best = None
    for gx in range(int(p[0] // 2) - 1, int(p[0] // 2) + 2):
        for gy in range(int(p[1] // 2) - 1, int(p[1] // 2) + 2):
            for (vx, vy, vr) in grid.get((gx, gy), ()):
                d = ((vx - p[0]) ** 2 + (vy - p[1]) ** 2) ** 0.5
                if abs(vr - p[2]) <= 0.01 * p[2] and (best is None or d < best):
                    best = d
    if best is not None and best < 0.25:
        matched += 1
        errors.append(best)
errors.sort()
print(f"world vertices of {FA} that land in {FB}'s picture: {tested}; on a vertex of {FB} (< 0.25 px, rhw within 1%): {matched} ({100.0 * matched / max(tested, 1):.1f}%)")
if errors:
    print(f"error px: median {errors[len(errors) // 2]:.4f} 90% {errors[int(len(errors) * .9)]:.4f} max {errors[-1]:.4f}")

# ---- check 2: per pixel. The hardware interpolates rhw linearly in screen space (gl_FragCoord.w = rhw); the pixel's world position from (x, y, rhw) with the formulas above
# must equal the perspective-correct interpolation of the three corners' world positions. Random pixels of random world triangles of frame A.
import random


def triangles(frame):
    data = open(f"{D}/frame_{frame:05d}.otvh", "rb").read()
    records = struct.unpack_from("<I", data, 12)[0]
    at, out = 16, []
    for _ in range(records):
        kind, size = data[at], struct.unpack_from("<I", data, at + 4)[0]
        payload = data[at + 8:at + 8 + size]
        at += 8 + size
        if kind != 1:
            continue
        topology, count = struct.unpack_from("<II", payload, 16)
        v = [struct.unpack_from("<4f", payload, 24 + 32 * k) for k in range(count)]
        if min(p[3] for p in v) == 1.0 and max(p[3] for p in v) == 1.0:
            continue
        if topology == 2:
            out += [(v[0], v[k], v[k + 1]) for k in range(1, count - 1)]
        elif topology == 0:
            out += [tuple(v[k:k + 3]) for k in range(0, count - 2, 3)]
    return out


rng = random.Random(1)
tris = [t for t in triangles(FA) if abs((t[1][0] - t[0][0]) * (t[2][1] - t[0][1]) - (t[2][0] - t[0][0]) * (t[1][1] - t[0][1])) > 100 and min(p[3] for p in t) > 0]
worst = 0.0
for _ in range(2000):
    t = rng.choice(tris)
    l1, l2 = rng.random(), rng.random()
    if l1 + l2 > 1:
        l1, l2 = 1 - l1, 1 - l2
    lam = (1 - l1 - l2, l1, l2)
    px = sum(lam[k] * t[k][0] for k in range(3))
    py = sum(lam[k] * t[k][1] for k in range(3))
    prhw = sum(lam[k] * t[k][3] for k in range(3))
    corners = [to_world(a, p[0], p[1], p[3]) for p in t]
    exact = [sum(lam[k] * t[k][3] * corners[k][c] for k in range(3)) / prhw for c in range(3)]
    mine = to_world(a, px, py, prhw)
    scale = max(abs(exact[c] - a["cam"][c]) for c in range(3))
    worst = max(worst, max(abs(mine[c] - exact[c]) for c in range(3)) / scale)
print(f"per pixel: 2000 random pixels of world triangles of frame {FA}: worst world-position error {worst:.2e} of the distance to the camera")
