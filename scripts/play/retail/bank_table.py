"""Retail into a level under GDB; at the first skater sound update (0x0049c970) writes the sound bank table (0x029d7d20, one record pointer a sound
number, 0 = not in the level's banks: SFX_PlayX logs "Playing unloaded sound N" for it) to OUT, then prints the empty slots asked for.
usage: bank_table.py LEVEL OUT [SOUND ...]"""
import sys
from types import SimpleNamespace

from tony import commands

level, out = int(sys.argv[1]), sys.argv[2]
cmds = ["break *0x0049c970", "continue", "delete", f"set logging file {out}", "set logging overwrite on", "set logging redirect on",
        "set logging enabled on", "x/512wx 0x029d7d20", "set logging enabled off", "kill", "quit"]
args = SimpleNamespace(headless=True, screenshot=None, record=None, unmute=True, level=level, game_args=[], session=None, port=None, pid=None)
ns = commands._level_debug_args(args, batch=True, headless_launch=True)
ns.gdb_commands = ["tony-skip-movies", f"tony-frontend-play 1 {level}", "tony-frontend-confirm", *cmds]
status = commands.debug_game(ns)
words = []
with open(out) as dump:
    for line in dump:
        if ":" in line:
            words += [int(word, 16) for word in line.split(":", 1)[1].split()]
for sound in (int(text, 0) for text in sys.argv[3:]):
    print(f"sound {sound}: {'loaded' if sound < len(words) and words[sound] else 'empty'}")
sys.exit(status)
