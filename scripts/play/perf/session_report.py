r"""One summary of a played run's diagnostics (OT_DIAG, the launcher's Debug mode: docs/LAUNCHER.md, "Diagnostics").

python scripts/play/perf/session_report.py RUN [RUN ...] [--slowest 8] [--scene TEXT]
  RUN: a run's folder (Logs\runs\<date_time>_...), its run.txt, or a Logs (or Logs\runs) folder for the newest run in it.
Prints the build (build.txt), each scene's summary lines, the slowest frames with where their time went, the driver's messages and the light profile's shares
by module, and the game's own assertions by message (the ones the original prints on every run marked). For the functions, name the profile with scripts/play/perf/profile.py RUN\profile.txt --dir <that build's Build folder> --scene TEXT.
"""
import argparse
import re
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("runs", nargs="+")
ap.add_argument("--slowest", type=int, default=8, help="how many of the slowest frames to show (each scene's first frame, a load, apart)")
ap.add_argument("--scene", help="only scenes whose label holds this text")
args = ap.parse_args()


def run_folder(given: str) -> Path:
    path = Path(given)
    if path.is_file():
        return path.parent
    if (path / "run.txt").is_file():
        return path
    runs = path / "runs" if (path / "runs").is_dir() else path
    folders = sorted(p for p in runs.iterdir() if (p / "run.txt").is_file())
    if not folders:
        raise SystemExit(f"no run folder in {given}")
    return folders[-1]


SLOW = re.compile(r"diag: slow frame (\d+) \(([\d.]+) s into scene (\d+), (.*?)\)( \(the scene's first\))?: ([\d.]+) ms \(median ([\d.]+)\) \| (.*)")
SCENE_END = re.compile(r"diag: scene (\d+) end: (.*?) \| (.*)")
SCENE = re.compile(r"diag: scene (\d+): (.*?) \| (.*)")
# the game's assertions the original prints too (docs/working/FEATURES.md, Traps): not a lead
ORIGINAL_ASSERTS = ("Failed to turn reverb on", "not four bits!", "Bad powerup type")

for given in args.runs:
    folder = run_folder(given)
    text = (folder / "run.txt").read_text(errors="replace").splitlines()
    print(f"== {folder.name}")
    if (folder / "build.txt").is_file():
        for line in (folder / "build.txt").read_text(errors="replace").splitlines():
            if line.startswith(("commit ", "subject ", "built ")):
                print(f"   {line}")
    if (folder / "result.txt").is_file():
        print("   " + (folder / "result.txt").read_text(errors="replace").strip()[:200])
    if not any(line.startswith("diag: on") for line in text):
        print("   no diagnostics in this run (Debug mode was off)")
    for line in text:
        if line.startswith(("video: GPU", "video: window", "video: display", "video: picture", "options: frame rate", "video: driver messages")):
            print(f"   {line[:220]}")
    scene_of_number = {}
    slow = []
    current_scene_wanted = True
    for line in text:
        if m := SCENE.match(line):
            scene_of_number[m.group(1)] = m.group(2)
        if m := SCENE_END.match(line):
            current_scene_wanted = args.scene is None or args.scene in m.group(2)
            if current_scene_wanted:
                print(f"\n   scene {m.group(1)} {m.group(2)}: {m.group(3)}")
            continue
        if line.startswith("diag:   ") and current_scene_wanted:
            print(f"     {line[len('diag:   '):]}")
        if m := SLOW.match(line):
            label = m.group(4)
            if args.scene is None or args.scene in label:
                slow.append((float(m.group(6)), bool(m.group(5)), m.group(1), label, float(m.group(2)), float(m.group(7)), m.group(8)))
        if line.startswith("profile: ") and (args.scene is None or args.scene in line):
            print(f"     {line}")
    played = [s for s in slow if not s[1]]
    firsts = [s for s in slow if s[1]]
    if played:
        print(f"\n   the slowest frames while playing ({len(played)} slow frames logged):")
        for ms, _, frame, label, into, median, rest in sorted(played, reverse=True)[: args.slowest]:
            longest = re.search(r"longest call (\S+) ([\d.]+) ms", rest)
            split = re.search(r"game update ([\d.]+).*?game drawing ([\d.]+) \| video calls ([\d.]+).*?present ([\d.]+) \(swap ([\d.]+)\)", rest)
            parts = (f"update {split.group(1)}, drawing {split.group(2)}, video {split.group(3)}, present {split.group(4)} (swap {split.group(5)})" if split else rest[:120])
            print(f"     {ms:7.2f} ms  frame {frame} ({label}, {into:.1f} s in, median {median:.2f}): {parts}"
                  + (f"; longest call {longest.group(1)} {longest.group(2)} ms" if longest else ""))
    if firsts:
        print("\n   the scenes' first frames (a load ends in it):")
        for ms, _, frame, label, *_ in sorted(firsts, key=lambda s: int(s[2])):
            print(f"     {ms:7.2f} ms  frame {frame} ({label})")
    asserts = {}
    for line in text:
        if line.startswith("game: ASSERT"):
            asserts[line[len("game: "):]] = asserts.get(line[len("game: "):], 0) + 1
    if asserts:
        print("\n   the game's assertions (count, message; * the original prints it too):")
        for message, count in sorted(asserts.items(), key=lambda kv: -kv[1]):
            print(f"     {count:6d} {'*' if any(known in message for known in ORIGINAL_ASSERTS) else ' '} {message[:200]}")
    messages = [line for line in text if line.startswith("diag: driver message")]
    if messages:
        print(f"\n   driver messages ({len(messages)} kinds shown):")
        for line in messages[:20]:
            print(f"     {line[len('diag: driver message '):][:240]}")
    print()
