# THPS2 on the R36S

A PortMaster-style port for ArkOS (RK3326, OpenGL ES). **No game files are included**: put your own data into
`thps2/data/` ([how to make it](DATA.md)). Copy `THPS2.sh` and `thps2/` into the device's `ports/` folder.

- Quit: Select + Start.
- Movies and music: bundled FFmpeg 8.0 libraries (LGPL), Bink only.
- Settings in `THPS2.sh`: `OT_GL_THREAD` (2 = GL thread), `OT_REFRESH` (60 or 77), `OT_FOG_DISTANCE` (100; lower is faster).
- Saves in `saves/`, log in `log.txt`.
- A/B and X/Y are swapped by `THPS2.sh`; start it with `OT_SWAP_BUTTONS=0` to undo.
- Start pauses, Select moves the camera (set by `THPS2.sh` in `config/s.ini`, made from `s.ini.default`).
- Licences of the bundled libraries: `thps2/licenses/`.
