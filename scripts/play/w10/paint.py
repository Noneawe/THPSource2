"""Weather W10: each level's paint (the mean colour of its world in the picture) and the gain that brings it toward the open levels' mean.

python scripts/play/w10/paint.py PREFIX [STOP] [--pull P] [--tint T]
  reads build/w2/<PREFIX>_L<n>_<STOP>/frame.bgrx (STOP: own, the default; or morning, midday, evening, night) for the 13 levels (scripts/play/w10/all_hours.sh),
  averages the world part of the picture (the lower 45 %, the middle 30 % of the columns left out: the skater stands there), and prints per level the mean, its luma and
  the gain {r, g, b}: brightness pulled by P (0..1, default 0.7) of the way to the open levels' mean luma, tint pulled by T (default 0.5) toward grey. Clamped to 0.7..1.6.
  With STOP other than own it only reports the means (to check how alike an hour looks after the gains).
"""
import struct
import sys
from pathlib import Path

ROOT = Path.home() / "THPSource2"
OUT = ROOT / "build" / "w2"
NAMES = ["Hangar", "School II", "Marseille", "New York", "Venice Beach", "Skate Street", "Philadelphia", "Bullring", "Chopper Drop", "Heaven",
         "Downhill Jam", "Skate Park", "Warehouse"]
INDOOR = {0, 5, 7, 9, 11, 12}


def world_mean(path):
    data = path.read_bytes()
    width, height = struct.unpack_from("<II", data, 0)
    px = memoryview(data)[8:]
    total = [0.0, 0.0, 0.0]
    count = 0
    left, right = int(width * 0.35), int(width * 0.65)
    for y in range(int(height * 0.55), height, 2):
        row = y * width * 4
        for x in range(0, width, 2):
            if left <= x < right:
                continue
            o = row + x * 4
            total[0] += px[o + 2]
            total[1] += px[o + 1]
            total[2] += px[o]
            count += 1
    return [t / count / 255.0 for t in total]


def luma(c):
    return 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    prefix = args[0]
    stop = args[1] if len(args) > 1 else "own"
    pull = float(sys.argv[sys.argv.index("--pull") + 1]) if "--pull" in sys.argv else 0.7
    tint = float(sys.argv[sys.argv.index("--tint") + 1]) if "--tint" in sys.argv else 0.5
    means = {}
    for level in range(13):
        path = OUT / f"{prefix}_L{level}_{stop}" / "frame.bgrx"
        if path.exists():
            means[level] = world_mean(path)
    open_levels = [l for l in means if l not in INDOOR]
    target = sum(luma(means[l]) for l in open_levels) / max(1, len(open_levels))
    print(f"open levels' mean luma {target:.3f} ({stop})")
    for level, m in means.items():
        y = luma(m)
        bright = (target / y) ** pull if y > 0 else 1.0
        gain = []
        for c in range(3):
            neutral = (y / m[c]) ** tint if m[c] > 0 else 1.0
            gain.append(min(1.6, max(0.7, bright * neutral)))
        print(f"{level:2d} {NAMES[level]:13s} {'in ' if level in INDOOR else 'out'} mean {m[0]:.3f} {m[1]:.3f} {m[2]:.3f} luma {y:.3f}"
              f"   paint {{{gain[0]:.2f}f, {gain[1]:.2f}f, {gain[2]:.2f}f}}")


if __name__ == "__main__":
    main()
