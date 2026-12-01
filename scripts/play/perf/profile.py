r"""Names and totals an OT_PROFILE samples file (scripts/play/perf/run.py ... OT_PROFILE=1): python scripts/play/perf/profile.py SAMPLES [--dir build/hooks/kits64] [--top 40] [--from N --to M]
or a light profile (OT_DIAG, the launcher's Debug mode: Logs\runs\<run>\profile.txt): ... profile.txt --dir <the install's Build folder, same build> [--scene TEXT] [--scenes]

Each line of a samples file is one sample, the leaf first: `module+hexoffset ...`; a light profile's lines are `count module+hexoffset ...`, each scene's under a
`# scene N label | M samples` line (--scene keeps the scenes whose line holds TEXT, --scenes lists them). A function's name is the nearest symbol before the offset in the module's `llvm-nm`.
Prints self time (the leaf) and inclusive time (any frame; a function counted once a sample) as a share of the samples in the game's own DLLs; samples whose leaf is
outside them (a wait in ntdll, the GL driver) are totalled apart as `elsewhere`."""
import argparse
import bisect
import os
import shutil
import subprocess
from collections import Counter

ap = argparse.ArgumentParser()
ap.add_argument("samples")
ap.add_argument("--dir", default=os.path.expanduser("~/THPSource2/build/hooks/kits64"))
ap.add_argument("--top", type=int, default=40)
ap.add_argument("--from", dest="first", type=int, default=0, help="first sample to count")
ap.add_argument("--callers", help="instead: the callers (parent, grandparent) of samples whose leaf name contains this text")
ap.add_argument("--to", dest="last", type=int, default=10**9)
ap.add_argument("--scene", help="a light profile: only the scenes whose `# scene` line holds this text (a level's name, or the scene's number)")
ap.add_argument("--frames", help="a raw profile (OT_PROFILE): only the samples of frames A:B (inclusive, numbered as the diagnostics' slow-frame lines), from its `# frame N` lines")
ap.add_argument("--scenes", action="store_true", help="a light profile: list its scenes and stop")
args = ap.parse_args()
nm = shutil.which("llvm-nm") or shutil.which("llvm-nm-18") or shutil.which("nm")
tables = {}


def table(module):
    if module not in tables:
        path = os.path.join(args.dir, module)
        syms = []
        if os.path.exists(path):
            out = subprocess.run([nm, "--numeric-sort", "-C", path], capture_output=True, text=True).stdout
            for line in out.splitlines():
                parts = line.split(None, 2)
                if len(parts) == 3 and parts[1] in "tTwW":
                    try:
                        syms.append((int(parts[0], 16), parts[2]))
                    except ValueError:
                        pass
            image = 0
            syms = [(a - image, n) for a, n in syms]
        syms.sort()
        tables[module] = ([a for a, _ in syms], [n for _, n in syms])
    return tables[module]


def name(token):
    module, _, offset = token.rpartition("+")
    keys, names = table(module)
    value = int(offset, 16)
    if not keys:
        return f"[{module}]"
    # nm of a PE gives the preferred-base virtual addresses; the samples hold offsets from the module's base
    i = bisect.bisect_right(keys, value + BASES.get(module, 0)) - 1
    return names[i][:110] if i >= 0 else f"[{module}+{offset}]"


def image_bases():
    bases = {}
    for module in ("opentony_standalone.dll", "opentony_spike_video.dll", "opentony_spike.exe", "opentony.exe"):
        path = os.path.join(args.dir, module)
        if os.path.exists(path):
            out = subprocess.run([shutil.which("llvm-objdump") or shutil.which("llvm-objdump-18") or "objdump", "-p", path], capture_output=True, text=True).stdout
            for line in out.splitlines():
                if line.strip().startswith("ImageBase"):
                    bases[module] = int(line.split()[1], 16)
    return bases


BASES = image_bases()
OURS = set(BASES)
self_t, incl_t = Counter(), Counter()
total = ours = 0
elsewhere = Counter()
callers = Counter()
scene_on = True
frame_range = tuple(int(x) for x in args.frames.split(":")) if args.frames else None
frame_now = 1
with open(args.samples) as f:
    for n, line in enumerate(f):
        if line.startswith("# scene "):
            if args.scenes:
                print(line[2:].rstrip())
            scene_on = args.scene is None or args.scene in line[len("# scene "):].split(" | ")[0]
            continue
        if line.startswith("# frame "):
            frame_now = int(line.split()[2])
            continue
        if frame_range and not (frame_range[0] <= frame_now <= frame_range[1]):
            continue
        if line.startswith("#") or not line.strip() or not scene_on:
            continue
        if n < args.first or n >= args.last:
            continue
        frames = line.split()
        weight = 1
        if frames[0].isdigit():   # a light profile: the stack's count first
            weight = int(frames[0])
            frames = frames[1:]
            if not frames:
                continue
        total += weight
        if frames[0].rpartition("+")[0] not in OURS:
            elsewhere[frames[0].rpartition("+")[0]] += weight
            continue
        ours += weight
        names = [name(t) if t.rpartition("+")[0] in OURS else None for t in frames]
        if args.callers and names[0] and args.callers in names[0]:
            callers[" <- ".join(x[:70] for x in names[:3] if x)] += weight
        self_t[names[0]] += weight
        seen = set()
        for nm_ in names:
            if nm_ and nm_ not in seen:
                seen.add(nm_)
                incl_t[nm_] += weight
if args.scenes:
    raise SystemExit(0)
if args.callers:
    pass
print(f"{total} samples; {ours} with the leaf in the game's DLLs; elsewhere: " + ", ".join(f"{m} {c}" for m, c in elsewhere.most_common(6)))
ours = ours or 1
print(f"\nSELF (share of {ours})")
for fn, c in self_t.most_common(args.top):
    print(f"{100 * c / ours:5.1f}%  {fn}")
print(f"\nINCLUSIVE (share of {ours})")
for fn, c in incl_t.most_common(args.top):
    print(f"{100 * c / ours:5.1f}%  {fn}")

if args.callers:
    print(f"\nCALLERS of {args.callers!r}")
    for k, c in callers.most_common(args.top):
        print(f"{100 * c / ours:5.1f}%  {k}")
