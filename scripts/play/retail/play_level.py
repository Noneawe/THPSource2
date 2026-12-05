"""Retail into a level headless under GDB, as `tony play --level` does, without its ISO mount (WSL has no loop devices; Wine's D: already maps
build/disc/files). usage: play_level.py LEVEL"""
import sys
from types import SimpleNamespace

from tony import commands

level = int(sys.argv[1])
args = SimpleNamespace(headless=True, screenshot=None, record=None, unmute=True, level=level, game_args=[], session=None, port=None, pid=None)
sys.exit(commands.debug_game(commands._level_debug_args(args, batch=True, headless_launch=True)))
