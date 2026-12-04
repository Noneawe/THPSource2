# THPS2 on R36S (personal build)

Not for distribution: it carries the build machine's glibc, dynamic loader and libstdc++, and the player's own game data in `data/`.

- Quit: Select + Start.
- Movies and music: bundled FFmpeg 8.0 libraries (LGPL), Bink only.
- Settings in `THPS2.sh`: `OT_GL_THREAD` (2 = GL thread), `OT_REFRESH` (60 or 77), `OT_FOG_DISTANCE` (100; lower is faster).
- Saves in `saves/`, log in `log.txt`.
- A/B and X/Y are swapped by `THPS2.sh`; start it with `OT_SWAP_BUTTONS=0` to undo.
- Start pauses, Select moves the camera (set by `THPS2.sh` in `config/s.ini`, made from `s.ini.default`).
