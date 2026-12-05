# scripts/play: the helper scripts of the working loop

These are the scripts that `docs/WORKING.md` and its sections name: headless runs, fuzzing, pictures, packaging, gate housekeeping, and the probes
and replays used to port a retail function. Until 2026-11-22 they lived in `build/<dir>/` (git-ignored) and were nearly lost in a cleanup;
they are tracked now.

- **Old references resolve by one rule:** `build/<dir>/<file>.py|.sh` in a plan, a phase log or a source comment is now
  `scripts/play/<dir>/<file>`. The directory names are kept (`m12`, `m10g`, `s9`, ...) so that rule always holds.
- **Outputs stay in `build/<dir>/`** (logs, runs, pictures, dumps); each script makes that directory when it runs. Run from the repository
  root: `bash scripts/play/m12/package.sh`, `.tools/venv/bin/python scripts/play/m12/replay_play.py ...`.
- **A new helper you will use again goes here**, in the directory of its area, with a line below. A one-off probe stays in `build/<dir>/`.
- Not recovered (rewrite when needed): `m12/menu_shots.py` (a menu's picture at any aspect: boot with SDL video under xvfb, Enter at polls 500
  and 600, frames as PNG and `.otvh`), `c1/ride.py`, `c1/capdiff.py` (camera rides), `m10e/kill.sh` (`p46/kill.sh` does the same),
  `p410b/hud_build.sh`, and Phase 4's `p410*`/`p411*` probes.

## Play mode: reproduce, fuzz, package

| Script | Does |
|---|---|
| `m12/package.sh` | `tony hooks build --arch 64` + `tony release package --arch 64`; log `build/m12/package.log` (then `tony release install`, `docs/WORKING.md`) |
| `m12/replay_play.py SCRIPT [POLLS] [NAME]` | replays a player's run (an `OT_INPUT_LOG` script from `scripts/input_log_to_script.py`) headless with the player's options |
| `m12/levels_spin.py [LEVEL ...]` | the standalone alone on levels: frames recorded and the stop, one line a level |
| `m12/fuzz_hangar.py`, `fuzz_career.py`, `fuzz_levels.sh`, `wide_fz.sh` | random inputs: Hangar riding, keys through the career menus, over many levels |
| `m12/rerun.sh`, `rerun_seed.py`, `wide_redo.sh` | rerun one seed, or every run a wineserver kill ended early |
| `m12/fuzz_compare.sh`, `fuzz_to_yml.py` | a fuzz seed against retail (untracked scenario files, removed after) |
| `m12/sym.py [--dll PATH] ADDR...` | names the addresses of a `CRASH c0000005` report |
| `m10e/killgates.sh`, `m10/killall.sh`, `p46/kill.sh` | stop a stuck gates run / trace chain / probe and its leaked Xvfb and Wine (by PID) |
| `retail/level_log.sh SECONDS LEVEL...` | retail headless into each level (no input): its own `THPCERR.LOG`, the game's prints with their numbers filled, kept as `build/retail_log/levelN.LOG` (the original's side of a `game:` line in a run.txt) |
| `retail/bank_table.py LEVEL OUT [SOUND ...]` | retail's sound bank table at the level's first skater frame: which sound numbers the level has (a `Playing unloaded sound N` that is empty there is the original's too) |
| `nb/bisect_gates.sh` | the smoke beside groups of the CPU lane (the open "gates full in one go" item) |

## Feature checks and pictures (templates: copy and adapt)

| Script | Does |
|---|---|
| `g9/ride.py`, `g9/replay_shots.py` | ride forward or replay a player's script and keep chosen frames as PNG |
| `g1/shot.py`, `g1/crop.py` | a level rendered headless (SDL GL under Wine + Xvfb), chosen frames as PNG; crops of them |
| `qs/run.py NAME LEVEL MODE DELIVERIES [poll:key:hold ...]` | a headless quick start with keys by poll |
| `qs/career.py NAME DELIVERIES SCORE KEYS` | PLAY's career headless through the real menus (levels unlocked); `ENTERS=4` and `right,right` start Marseille's career contest |
| `qp/run.py SCRIPT TAG MODE` | a headless quick start replaying a script, frames 300..2400 |
| `fr/sweep.py`, `fr/trick.py`, `fr/trf.py` | frame-rate checks: parallel sweeps (4 workers, staggered), tricks at 30/60, traffic and platforms per delivery |
| `g4/census.py`, `sweep.py`, `table.py`; `t1/census.py` | level-of-detail census over levels and its table; texture census (texture dump on) |
| `stats/gap_totals.py [IMAGE]` | each level's gap count from the retail gap checklist in a static image (the launcher's `kLevelGapTotals`, Stats > Levels) |
| `stats/goal_names.py [IMAGE]` | each level's ten career goals as the level table words them, from a static image (the launcher's `level_goals`, a level's page in Stats) |
| `nb/umedia.py`, `nb/badmusic.sh` | a non-ASCII media folder; unplayable songs in the custom soundtrack |

## Performance (the FPS log's `video: frame split` and `video: atmosphere per frame` lines: `docs/LAUNCHER.md`, OT_FPS)

| Script | Does |
|---|---|
| `perf/same_frames.py DIR_A DIR_B [--except X0,Y0,X1,Y1]` | the pixels that differ between two runs' `frame_NNNNN.png` (exit 1 if any; their box is printed): a rendering speed-up that must not move a pixel, checked by replaying one input with the old and the new build, or with `OT_GL_BATCH=0` on the same build (`w4/run.py`, same frames, e.g. with `OT_MSAA=4 OT_ALPHA_TO_COVERAGE=1 OT_AMBIENT_OCCLUSION=high`, `OT_TEXTURE_FILTER=smooth OT_ANISOTROPY=16 OT_HUD_FILTER=sharp OT_INTERNAL_RESOLUTION=960`, `OT_INTERNAL_RESOLUTION=psx` as well). With `OT_FPS` on, the counter's digits differ between any two runs: `--except 600,0,639,20` at 640 x 480 |
| `perf/run.py TAG LEVEL POLLS [SCRIPT] [VAR=value ...]` | a headless quick start of the x86-64 build with the FPS log (no frame stream kept, as in the player's run); `OT_PROFILE=1` also writes `build/perf/TAG/samples.txt`. The GPU numbers are llvmpipe's and mean nothing; the game's own CPU time (update, drawing) does |
| `perf/profile.py SAMPLES [--callers TEXT] [--scene TEXT] [--scenes] [--frames A:B]` | `--frames`: a raw profile's samples of those frames only (its `# frame N` lines, numbered as the diagnostics' slow-frame lines; the raw profile also writes `SAMPLES.times`, each sample's time in microseconds, one a line, to find a stretch the sampler did or did not catch). Names an `OT_PROFILE` samples file, or a run's light profile (`profile.txt`, Debug mode; `--dir` the Build folder of that build, `--scene` one level), with the DLL's symbols: self and inclusive time by function (callers of one function with `--callers`) |
| `perf/windows_rig.sh setup` / `run LABEL [VAR=value ...]` | timing runs on the person's real GPU from WSL, one at a time: a windowed copy of the test install beside it (`diagtest`: its own Build, Config, Logs; Data a junction to the test install's), a School II quick start with the sound off, ended by `OT_SPIKE_FRAMES` (9000: about 75 s at 120 fps), each run's folder kept in `diagtest/keep/LABEL`. `setup` again after each install. Never `rm -rf` the rig from WSL (Data is a junction) |
| `perf/windows_compare.py LABEL ...` | the busy part of a frame (update, drawing, video calls, present less the swap: at a cap every frame takes the cap's time) of each kept rig run: the A/B on the real GPU |
| `perf/session_report.py RUN [--scene TEXT] [--slowest N]` | one summary of a played run's diagnostics (Debug mode, `OT_DIAG`: docs/LAUNCHER.md "Diagnostics"): the build, each scene's summary, the slowest frames and their longest call, the driver's messages, the light profile's shares by module, the game's assertions by message (the ones the original prints too marked `*`). RUN is a run folder or a `Logs` folder (its newest run) |
| `perf/compare.py TAG ...` | the mean `frame split` of each run's heavy half-seconds (3000+ draws a frame): the A/B for a CPU speed-up (same scene, old build then new) |

## Reconstruction (porting a retail function: `docs/working/RECONSTRUCTION.md`)

| Directory | Scripts |
|---|---|
| `m10/` | `gen.sh` (rows, `hooks generate`, DLL build), `cycle.sh`, `parity.sh`, `lk.sh SESSION` (symbolise a run's caller words), `bytes.sh ADDR N`, `dis.sh`, `decomp.sh`, `cov10c.py`, TRG trace runs |
| `m10e/` | `dis2.sh ADDR LEN` (disassembly across module files), `nb.sh` (native build), probe templates `*_trace.py` (loops, leaves, two functions in one probe), Ob_AI trace/replay chain, `mutate.sh`, `eol.sh`, `jt.sh`, `respin.sh`, `spin.py` |
| `m10c/` | `nb.sh` |
| `m10g/` | `mutate.py` + `mut23.py`/`mut24.py`/`mut24b.py` (mutant lists), captures `cap23.sh`/`cap24.sh`/`cap24c.sh`/`chainG.sh`, replays `rep_one.sh`/`repall.sh`/`rep_bit.sh`, `next.sh` (rows + build + spin, prints the next FATAL), watches `w22.sh`/`sp22.py`/`rw.sh`/`whw22.sh`/`retail_watch2.py`, dumps `whd22.sh`/`zd22.py`/`s25*.py`/`rd20.sh`/`vx22.*`/`ar22.sh`, `rowless.py`, `vtscan17.py`, `rail23*.sh` |
| `m10h/` | `reach.py`, `reach_report.py` (resolver traces) |
| `s9/`, `s9a/` | dump diffs `ddiff.py`/`zdiff.py`/`zones.py`/`arena.py`, `retail_watch.py`, `boot_run.py`, `cycle.sh`; `s9a/build.sh`, `sw.py`, `lk.py` |
| `s10d/` | `arity2.py` (live `ServiceFault` sites), `dis.sh` |
| `standalone-warehouse/` | `realdiff.py A B` (masked `.data` diff), `run.sh` |
| `p51t/` | `crashbis.py SCENARIO` (which rows crash a session) |

## Weather (plan `weather.md`, W1: the draw census and the pixel-to-world check)

| Script | Does |
|---|---|
| `w1/probe.patch` + `w1/w1_probe.hpp` | the draw probe, **not in the tree**: copy the header to `src/runtime/`, `git apply scripts/play/w1/probe.patch`, `ninja -C build/hooks/kits opentony_standalone` (and `kits64`); with `OT_W1_PROBE=file` the game logs per submit scope its arena range (`S`), each polygon's scope and model flags (`A`), each draw's flags, depth, texture and colour (`D`), the camera (`C`, `E`) and the state words (`G`). `git checkout` the four files and delete the header after |
| `w1/probe.py TAG LEVEL FRAMES SHOTS` | a level headless with the probe on: `build/w1/TAG/probe.txt`, `.otvh` and PNGs (32-bit build) |
| `w1/all_levels.sh`, `w1/sheet.py` | the probe over the 13 levels; a contact sheet of them |
| `w1/replay.py SCRIPT POLLS TAG LEVEL [EVERY] [VIDEO=1] [VAR=..]` | a player's script replayed (64-bit) with the probe; `VIDEO=1` keeps every frame's `.otvh` (200 KB each) |
| `w1/analyze.py`, `w1/census.py` | classes of a frame's draws by scope; the per-level table of sky, fog and colours |
| `w1/unproject.py TAG A B` | the checked pixel-to-world formulas on two recorded frames (needs `VIDEO=1` frames) |
| `w1/cover.sh` (`cover.cpp`) | the share of each level's floor with a face above it, from the level's `.PSX` |
| `w1/lights.py`, `w1/lighttable.py` | type 500/501 nodes per level from the TRGs; the game's per-level light records from `THawk2.exe` |


## Weather W2: the clock (plan `weather.md`)

| Script | Does |
|---|---|
| `w2/shot.py TAG LEVEL FRAME [VAR=..]` | a level headless (32-bit, SDL GL under Wine + Xvfb) with e.g. `OT_ATMOSPHERE=hour=23.5`: `build/w2/TAG/frame.png` in the right colours; `--diff A B` (mean and worst step, pixels over 1) and `--sheet OUT COLUMNS TAG..` (a grid of frames) |
| `w2/hours.sh LEVEL PREFIX [FRAME]` | the game's own picture and the four stops (7, 12.5, 18.5, 23.5 h) of one level, as `build/w2/PREFIX_sheet.png` (about 45 s; run levels one after another, not in parallel) |

## Weather W4: night lights (plan `weather.md`)

| Script | Does |
|---|---|
| `w4/run.py SCRIPT TAG LEVEL POLLS FRAMES [VAR=..]` | a player's input script (`scripts/input_log_to_script.py RUN/input.txt -o x.txt`) replayed in a quick start (32-bit, SDL GL under Wine + Xvfb) with e.g. `OT_ATMOSPHERE=hour=23.5 OT_FRAME_RATE=120`; the frames named come out as `build/w4/shots/TAG/frame_NNNNN.png` (about 3.5 minutes for 2,500 polls; the recorded stream of every frame is deleted) |
| `w4/candidates.py DUMPDIR OUTDIR` | contact sheets (`cand_N.png`, the index in each cell) of the dumped world textures that might be light sources, and `cands.json`: how the built-in list `src/hal/sdl/lit_textures.h` was picked by eye |
| `w5/cover.sh` | the cover map of each outdoor level as a picture (`build/w5/cover_L<level>.ppm`, `cover_sheet.png`): grey by height, red where there is ground under a roof (`OT_COVER_DUMP`) |
| `w5/weather.sh LEVEL PREFIX [FRAME]` | one level in the game's own picture and each weather (misty, rain, storm, snow, sunny) side by side -> `build/w2/<PREFIX>_sheet.png` |
| `w6/ground.sh LEVEL PREFIX [FRAME] [HOUR]` | W6: one level's ground in the game's own picture, rain with the wet ground off (W5), rain with it and snow -> `build/w2/<PREFIX>_sheet.png` (2 x 2) |
| `w7/seam.py FOLDER` | W7: the weather sound's loops (WAVs from `OT_AMBIENCE_DUMP`) at their seam, last and first 15 ms, as `FOLDER/seams.png`, with each loop's step across the seam against its own steps |
| `w4/litscore.py DUMPDIR TAG` | the score behind the candidates (bright share, dark share, warm tint) and what the strict rule calls lit in one run's textures (`pc-L3` = New York, PC set) |
| `w10/all_hours.sh PREFIX [FRAME] [LEVELS..]` | W10: `w2/hours.sh` over the 13 levels one after another (Default and the four stops each) -> `build/w2/<PREFIX>_L<n>_sheet.png`, about 11 minutes |
| `w10/paint.py PREFIX [STOP]` | W10: each level's world colour in those frames (lower 45 %, the skater's columns out) and the paint gain toward the open levels' mean (`LevelInfo.paint`); with a stop, how alike that hour looks |
| `daynight/pass.sh LEVEL PREFIX` | Day to Night: a 30-second day headless (free skate, 30 fps: frame 900 is night), frames 120, 900 and 1800 over the fixed hours 7, 15 and 23.5 -> `build/w2/<PREFIX>_sheet.png` (about 2 minutes) |

## Split screen SS1: the two-player probe (plan `Splitscreen.md`)

| Script | Does |
|---|---|
| `ss1/ss1_probe.hpp` + `ss1/probe.patch` | the probe, **not in the tree**: copy the header to `src/hooks/kits/`, `git apply scripts/play/ss1/probe.patch` (the layout reset at `0x00468520`, the quick start's level select, port 1 after the bindings), `ninja -C build/hooks/kits opentony_standalone` (and `kits64`). `OT_SS1=LAYOUT[,P2SKATER]` makes the quick start a two-player game whose draw keeps that layout (use 0 for Horse: it has one skater), `OT_SS1_MODE=5\|7\|8\|9`, `OT_SS1_TWOP=0` (modes 5, 8, 9: the two-player byte diverts to the network form), `OT_SS1_P2=POLL:MASK:HOLD,...` (port 1's mask in hex), `OT_SS1_TRACE=A:B` (both skaters and `Rnd` every poll); `ss1:` lines whenever a game word changes. `git checkout` the four files and delete the header after |
| `ss1/shot.py TAG LEVEL POLLS FRAMES [poll:key:hold ...] [VAR=..]` | a two-player quick start headless (32-bit, SDL GL under Wine + Xvfb) with the probe built in: `build/ss1/TAG/frame_NNNNN.png` and `output.txt`. `perf/run.py TAG 0 3000 - OT_SS1=1,1` times a split level (64-bit build with the probe) |
| `ss2/shot.py TAG LEVEL POLLS FRAMES [poll:key:hold ...] [VAR=..]` | a Split Screen launch headless as the launcher makes it (no probe): give `OT_SPLIT_SCREEN=mode=5,layout=stack,p2=3:0,time=1`, `OT_P1_INPUT`, `OT_P2_INPUT=pad2` or `keys:...`; scripted input with `OT_INPUT_LOG` (`pad2` lines drive the second controller; Enter on `key down 1c`), `OT_SPLIT_TRACE=1` for `split: poll` lines (Enter's key byte, control mode, game mode, players, layout, game status, GStatus, Horse's turn, Tag's "it"), `OT_INPUT_TRACE=1` for both ports' masks. `build/ss2/TAG/frame_NNNNN.png`, `output.txt`. FRAMES are video frames, the key polls are input polls: time keys from the `split: poll` lines |
| `ss4/duel_input.txt` | an `OT_INPUT_LOG` script for `ss2/shot.py`: both players skate forward on Hangar and land ollie + flip lines (player one on the keyboard, `OT_P1_INPUT=keyboard`; player two on the second pad, `OT_P2_INPUT=pad2`), then Enter at poll 2100 past a one-minute round's GAME OVER. With `OT_SPLIT_SCREEN=mode=combo,layout=side,p2=1:0,time=1` and `OT_SPLIT_RESULT=Z:<file>` it plays a Combo Duel to its result line; add `OT_ASPECT=16:9 OT_WINDOW_SIZE=1280x720 OT_HUD_ANCHOR=1` for the wide side by side |
| `ss6/gap_hunt.py FIRST_SEED COUNT [POLLS]` | two-minute Gap Hunts on the Hangar through `ss2/shot.py` (player one on the keyboard with `s12/goal.py`'s trick-heavy random keys, player two idle on the second pad, Enter past GAME OVER): the round's line per seed, output in `build/ss6/sSEED/`. An attempt to see a gap land in a split level (seeds 1 to 3 landed none) |

## Stats S1: the memory probe (plan `stats.md`)

| Script | Does |
|---|---|
| `s1/s1_probe.hpp` + `s1/probe.patch` | the probe, **not in the tree**: copy the header to `src/hooks/kits/`, `git apply scripts/play/s1/probe.patch` (one include and one call in `options_each_poll`), `ninja -C build/hooks/kits opentony_standalone` (and `kits64`); with `OT_S1_PROBE=1` the game prints `s1:` lines to stdout: the level words when one changes (`G`: exit code, status, pause words, replay, demo, mode, players, level, player pointers, career words, cheats), the skater's words when one changes (`S`: state, manual, bail, counters, stack count, landing flags, position, velocity, gravity) with the stack's entries and the best combo's text, and a `SEC` line every 60 game ticks (polls, host ms, 30 Hz frames). `git checkout src/hooks/kits/standalone_options.cpp`, delete the header and rebuild after |
| `s1/scenario.py RATE NAME TICKS EVENTS [poll:key:hold ...]` | the Warehouse scripted with action masks by game tick (as `fr/trick.py`) and menu keys by poll, at 30, 60 or 120, probe on: `build/s1/NAME_RATE.txt`. A pause is left with a key (Enter on Continue: the actions count physics frames, which stop while paused); at 60 the Enter by poll did not leave the pause |
| `m12/replay_play.py` with `XTR_OT_S1_PROBE=1` | a player's recorded run with the probe (S1 replayed the person's runs of 11-24 and 11-25 at 120) |

## Stats S3: the collector (plan `stats.md`)

| Script | Does |
|---|---|
| `s3/scenario.py RATE NAME TICKS EVENTS` | `s1/scenario.py` with the collector on and no probe: `OT_STATS_FILE` = `build/s3/NAME_RATE.tsv`, the run's output `build/s3/NAME_RATE.txt`. Events as S1's (`ev1.txt`: the first action must not be at tick 0, it moves through the menus); the run ends at the scenario's delivery cap, so its visit is a prefix of the script. The 32-bit DLL runs it: `tony hooks build` first. `m12/replay_play.py` with `XTR_OT_STATS_FILE='Z:\...\x.tsv'` replays a player's run with the collector on |

## Stats S4: motion (plan `stats.md`)

| Script | Does |
|---|---|
| `s4/probe_times.py PROBE_LOG` | the air, grind, manual, wall and lip times (and the longest of each) of the first level loop in an S1 probe log (`build/m12/replay/s1single/output.txt`), by S4's rules from the probe's change lines: compare with the collector's `visit` line for the same replay |
| `s5/probe_tricks.py PROBE_LOG [STATS_TSV]` | the landed lines of the first level loop in an S1 probe log by S5's rules (tricks by name, switch, gaps, lines, landings, longest line, best combo and its text); with a stats file, its first visit beside it and the differences named |

## Stats S7 to S10: the Stats page's screenshots (plan `stats.md`)

| Script | Does |
|---|---|
| `s7/shot.sh TSV\|none PAGE OUT.png [W,H]` | the 64-bit launcher (`build/hooks/kits64/THPSource2.exe`: `cmake --build build/hooks/kits64 --target THPSource2`) draws `--page PAGE` (`stats`, `stats-levels`, ...) against that stats file under Wine and Xvfb, in a scratch install `build/s7/inst` whose `Data/Game` and `Data/Unpacked` (the trick list) link to the test install's; a level's or a skater's page is `stats-level-N`, `stats-skater-N`; `XVFB_SCREEN=1600x2400x24` for a size taller than 1200 |
| `s12/goal.py FIRST_SEED COUNT` | the Hangar's career through the real menus with trick-heavy random keys and the stats collector on (`build/s12/sSEED/stats.tsv`), a line per seed with its visit's goals: an attempt at the High Score goal headless (none of seeds 1 to 3 reached it) |
| `s7/makeup.py OUT one\|many` | a made-up `stats.tsv`: one visit, or 60 visits over six levels and four skaters (an Air Junkie, a Nemesis on Marseille) |
| `s7/bmp2png.py IN.bmp OUT.png` | a `--screenshot` BMP as a PNG (no PIL in the venv) |
