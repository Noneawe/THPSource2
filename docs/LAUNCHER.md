# THPSource2 launcher

`THPSource2.exe` is the program a player starts. It sits in front of `opentony.exe`, which still does the first-run reads, the
run logs and the hang watchdog (docs/PLAYING.md):

## The install folder

The root holds the launcher and `README.md`; everything else is in a folder of its own (`src/launcher/layout.hpp` is the one place that names them,
shared by the launcher and `opentony.exe`; `tony release install` makes the folder, docs/BUILDING.md). It can be anywhere, also under a path with letters outside
the system's code page (`C:\Users\Дмитрий\...` on a Western Windows): `opentony.exe` and the x86-64 `opentony_spike.exe` run with the UTF-8 code page
(`src/hooks/kits/utf8.manifest`, Windows 10 1903 and later), and the paths the game hands to FFmpeg and SDL are UTF-8:

| Folder | Holds | Read or written by |
|---|---|---|
| `Build\` | `opentony.exe`, `opentony_spike.exe`, `opentony_standalone.dll`, `opentony_spike_video.dll`, `SDL3.dll`, the FFmpeg DLLs | the launcher starts `Build\opentony.exe`, which starts the rest |
| `Config\` | `THPSource2.ini`, `TH2_OPT.CFG`, `TrickSets.ini`, `Presets.ini` (the player's own presets) | the launcher; the game (`OPENTONY_SETTINGS`, `OPENTONY_CONFIG_DIR`) |
| `Data\Game\` | `THawk2.exe`, `ALL.PKR`, `Music\`, `med\Movies\` (or the installed game elsewhere, `[Launcher] GameDir`) | the launcher's import; `opentony.exe` (`--game-dir`, `OPENTONY_GAME_DIR`, `OPENTONY_MEDIA_DIR`) |
| `Data\Unpacked\` | `thawk2_static.img`, `data\` (ALL.PKR unpacked), stamps: made by `opentony.exe --prepare`, safe to delete | `opentony.exe`, the game (`OPENTONY_DATA_DIR`) |
| `Data\TextureDump\` | the game's own textures as `<key>.png` + `index.tsv`, `seen.tsv` (the texture census): safe to delete | `opentony.exe` with `OT_TEXTURE_DUMP` (set by Debug mode); the upscaler reads it |
| `Data\TrueColour\` | the PC port's 24-bit bitmaps in all 8 bits a channel, `<key>.png` + `stamp.txt`: safe to delete | the launcher makes it at the first PLAY after an import (seconds); the game reads it (`OT_TEXTURE_PACK`) |
| `Data\Upscaled\` | the upscaled set, `<key>.png` + `stamp.txt`: safe to delete | the upscaler writes it; the game reads it (`OT_TEXTURE_PACK`) |
| `Data\Upscaler\` | `upscayl-bin.exe`, `models\`, `texture_classes.tsv` (downloaded, not shipped: `re/config/upscaler.yml`) | the upscaler |
| `Saves\` | `*.SAV`, `*.PRK`; `highscores.tsv` (every finished run, "Scores" below); `stats.tsv` (what the game collects as you skate, "Stats" below) | the game (`OPENTONY_SAVES_DIR`; `OT_SCORES_FILE`; `OT_STATS_FILE`); the launcher reads both |
| `Mods\` | loose files that replace the game's (docs/HOOKS.md) | the game (`OPENTONY_MODS`) |
| `Screenshots\` | screenshot hotkey (F8) pictures | the game (`OT_SCREENSHOTS`) |
| `Logs\` | `runs\`, `sessions.txt`, `reports\`; with Debug mode also `notes.txt`, `crashes.txt` | `opentony.exe`; the launcher (`reports\`) |
| `Licenses\` | `THIRD_PARTY_NOTICES.md` and the licence texts | nothing: for the reader |

The game still builds the names of its saves, parks and options file from the folder it runs in (the game folder, its working directory). The standalone
answers for exactly those names (`*.SAV`, `*.PRK`, `TH2_OPT.CFG` of the working directory) from `Saves\` and `Config\`, in one place:
`user_path` in `src/hooks/kits/standalone_userdata.hpp`, used by the file backend and by the host's stat, find and remove calls (so the memory card's scan of
`*.SAV` looks in `Saves\`). Unset, the variables leave everything where retail put it. `opentony.exe` sets them.

The launcher itself sits in the root while `SDL3.dll` is in `Build\`: `SDL3.dll` is delay-loaded (`-Wl,--delayload=SDL3.dll`), `main()` points the DLL search at
`Build\` before the first SDL call, and `SDL_MAIN_HANDLED` keeps SDL's own `WinMain` (which would call `SDL3.dll` first) out.

## What the launcher does

1. **Finding the game files.** The player points the launcher at one of two sources:
   - a folder: an installed game (`THawk2.exe` beside `ALL.PKR`), used where it is, or the disc as a drive letter or a copy of it
     (`SETUP\data`, `SETUP\med`), which is imported;
   - a disc image (`.iso`, or a raw `.bin`/`.img` with Mode 1 or Mode 2 sectors), read directly with no mounting.

   An import copies `THawk2.exe`, `ALL.PKR`, `Music\` and `med\Movies\` into `Data\Game` (the default; `[Launcher] GameDir` is empty then, so a moved install
   still finds its files). Two builds of `THawk2.exe` are used: the Activision Value re-release's (the SHA-256 in `re/config/native_hooks.yml`) and the
   original 2000 release's unprotected one (`re/xref/config.yml` `variants.original_2000`; `opentony.exe --prepare` rebuilds its static data at the
   re-release's addresses from `src/launcher/original_2000_static.inc`). Any other is refused after the 1.4 MB exe is copied and before the 190 MB
   package, except the original 2000 disc's copy-protected one: that import copies everything else and then says to put the unprotected exe in its place.
   The launcher then runs `opentony.exe --prepare` once.
2. **Settings.** These are kept in `Config\THPSource2.ini`, using PARTYMOD's `partymod.ini` layout (sections `[Window]`, `[Graphics]`,
   `[Gamepad] MovementStick`) plus `[Game]` and `[Launcher]` sections of its own. The launcher does not import a `partymod.ini`.
   A file without `[Launcher] SettingsVersion=2` is from before the graphics options did anything: its `UsePSXTextures`, `TextureFilter` and
   `InternalResolution` were placeholders, and read as the enhanced defaults.
3. **Bindings.** These are the game's own `[KEYBOARD]` and `[JOYPAD]` sections, in the same file: there is one settings file, and the game reads it
   (`OPENTONY_SETTINGS`; its other sections are `[VERSION]`, `[VIDEO]`, `[NETWORK]`). Its Options menu writes them there too. The launcher's editor keeps
   every line it does not own, so each side leaves the other's sections as they are.
4. **Play.** The launcher saves, sets the environment below, runs `Build\opentony.exe --root <install> --game-dir <game> [--movies]`, hides itself while the
   game runs, and comes back with the run's `sessions.txt` line.

Sources: `src/launcher/thpsource2/`. The `core/` folder is portable, with no SDL or Windows code: the INI editor, settings, bindings,
ISO 9660 reader, game-file checks and import. It is tested natively as `opentony_launcher_core_test`. `app/` holds the SDL3 and Dear
ImGui window, and the Windows process and Explorer calls. The launcher is built with the 64-bit kits
(`./tony.sh hooks build --arch 64` → `build/hooks/kits64/THPSource2.exe`). Dear ImGui is pinned in `re/config/imgui.yml`.

## What the game reads

Every setting is wired. Every run sets every variable in the list; an empty value unsets it, so nothing leaks from one run into the next. The
standalone logs what it made in `run.txt` (`video: window ...`, `video: picture 1280 x 720, rendered at ...`, `options: ...`), including one `video: GPU <vendor> | <renderer> | OpenGL <version>` line (with the video memory where the driver reports it: NVIDIA's and AMD's extensions only) that names the GPU a crash report's DLL belongs to.

| Launcher setting | `THPSource2.ini` | Environment | Done in |
|---|---|---|---|
| Window / borderless / fullscreen | `[Window] Windowed`, `Borderless` | `OT_WINDOW_MODE` = `windowed`, `borderless`, `fullscreen` | standalone_video.cpp |
| Resolution (0 = automatic) | `[Window] ResolutionX`, `ResolutionY` | `OT_WINDOW_SIZE` = `WxH` (unset: the largest window of the picture's shape the desktop holds); fullscreen with a size = exclusive mode | standalone_video.cpp |
| Vertical sync | `[Window] VSync` (0 off by default; -1 driver default) | `OT_VSYNC` = `0` or `1` | standalone_video.cpp |
| Frame rate | `[Window] FrameRate` (60 default for a new file, 30 or 120; anything else is 30) | `OT_FRAME_RATE` = `60` or `120` (empty at 30) | frame_pacing.hpp, standalone_seams.cpp |
| Picture shape | `[Window] Aspect` (0 follow the window, 1 4:3, 2 16:9, 3 16:10, 4 21:9; an older file's 5, the stretched 4:3, is read as 0) | `OT_ASPECT` = `window`, `4:3`, `16:9`, `16:10`, `21:9` (the game also takes `stretch`, which the launcher no longer offers) | standalone_video.cpp, standalone_options.cpp |
| Field of view on a wide picture | `[Window] FovAdjust` (default on) | `OT_FOV` = `adjust` (Hor+) or `fixed` (the 4:3 horizontal angle at every shape) | standalone_options.cpp (`write_wide_aspect`) |
| HUD anchored in a level | `[Window] HudAnchor` (default on; greyed with a 4:3 picture) | `OT_HUD_ANCHOR` = `1` or `0` | draw_kit.cpp (`place_hud_group`), hud_display.cpp (`ElementScope`), host_options.hpp |
| HUD size | `[Window] HudSize` (0 = Auto, else 50 to 150 percent) | `OT_HUD_SCALE` = percent (the launcher turns Auto into a number from the window's height, or the display's, when it starts the game) | same |
| HUD margin (no launcher row: set by hand) | `[Window] HudMargin` (0 to 10 percent) | `OT_HUD_MARGIN` = percent of the picture kept clear at an anchored edge | same |
| Render resolution | `[Graphics] InternalResolution` (0 PSX 240 lines, 1 PC 480, 2 Native, the window's own; a file from before the list was cut to three, with 3 or 4, reads as 2) | `OT_INTERNAL_RESOLUTION` = `psx`, `pc`, `window` (the engine also takes `960`, `1920` or another line count, for scripted runs) | sdl_video_gl.cpp |
| Smooth edges | `[Graphics] MSAA` (0, 2, 4, 8) | `OT_MSAA` | sdl_video_gl.cpp |
| Texture filter | `[Graphics] TextureFilter` (0 sharp, 1 smooth) | `OT_TEXTURE_FILTER` = `sharp`, `smooth` | sdl_video_gl.cpp |
| Texture detail | `[Graphics] Anisotropy` (0 off, 1 mip maps, 2, 4, 8, 16; default 16; greyed with sharp textures) | `OT_ANISOTROPY` = `0`, `trilinear`, `2` .. `16` (`0` while the texture filter is sharp) | sdl_video_gl.cpp |
| Sharp menus and HUD | `[Graphics] SharpHud` (default on, also for a file without the key; greyed with sharp textures; Enhanced on, the Original presets off) | `OT_HUD_FILTER` = `sharp` or `smooth` (`smooth` while the texture filter is sharp) | sdl_video_gl.cpp |
| Output (the launcher's name for the scaling) | `[Graphics] Scaling` (0 Clean, 1 Sharp pixels, 2 Nearest pixels, 3 CRT; the looks scale a picture smaller than the window, so they exist at the PlayStation and PC sizes only: at Native the launcher greys the row, shows Clean and sends `smooth`, keeping the stored choice; the Original PlayStation preset is 3) | `OT_SCALING` = `smooth`, `sharp`, `nearest`, `crt` (CRT: scanlines that follow the target's lines, a soft blur across them, a faint aperture mask from four output pixels a line; a target larger than the window is box-filtered instead) | sdl_video_gl.cpp |
| Curved screen | `[Graphics] CrtCurve` (default off; on in the Original PlayStation preset only, part of a preset's match) | `OT_CRT_CURVE` = `1` or `0`: the picture bent as on a curved tube, a barrel warp (1/32 across, 1/24 down at the corners) with the screen's edge a rounded rectangle (corner radius 3% of the height) faded over one output pixel and black outside it. Independent of the output and the render resolution: the warp is in every present shader (the box filter, sharp, CRT and a plain one for linear and nearest), so each reads the picture at the warped place | sdl_video_gl.cpp (`curve_warp`) |
| PlayStation dither | `[Graphics] PSXDither` (default off, on in the Original PlayStation preset only; greyed unless the resolution is PlayStation) | `OT_PSX_DITHER` = `1` or `0` (`0` unless the resolution is PlayStation): the 4 x 4 matrix and 5 bits a channel over the whole finished picture before scaling | sdl_video_gl.cpp |
| Ambient occlusion | `[Graphics] AmbientOcclusion` (0 off, 1 low, 2 high; default High, High in Enhanced and off in the originals; a launcher file from before the key reads off) | `OT_AMBIENT_OCCLUSION` = `off`, `low`, `high` | sdl_video_gl.cpp |
| Smooth cut-out edges | `[Graphics] SmoothCutouts` (default on; greyed without multisampling) | `OT_ALPHA_TO_COVERAGE` = `1` or `0` (`0` without multisampling) | sdl_video_gl.cpp |
| Supersampling | `[Graphics] Supersample` (100 off, 150, 200, 300, 400; default 200, a value that is not an option is off; greyed for PSX and PC) | `OT_SUPERSAMPLE` = `1`, `1.5`, `2`, `3`, `4` (`1` for PSX and PC) | sdl_video_gl.cpp |
| PSX colour | `[Graphics] PSXColor` | `OT_PSX_COLOR` = `0` or `1` | draw_kit.cpp (`Presentation`) |
| PSX textures | `[Graphics] UsePSXTextures` | `OT_PSX_TEXTURES` = `0` or `1` | standalone_files.cpp |
| Fog distance | `[Graphics] FogDistance` (100 / 150 / 275 / 500 / 1000 = off; the launcher shows them as multiples of the level's own: PlayStation (1x), PC (1.5x), Dreamcast (2.75x), Far (5x), Off) | `OT_FOG_DISTANCE` = percent or `off` | standalone_options.cpp |
| Object detail distance | `[Graphics] DetailDistance` (100 the game's, 200, 400, 1000 = maximum; default maximum, also for a file without the key; Enhanced maximum, the Original presets 100) | `OT_DETAIL_DISTANCE` = `100`, `200`, `400` or `max` (`100` is the game's own) | standalone_options.cpp; runtime/host_options.hpp, `RenderKit::render_objects` |
| Movement stick | `[Gamepad] MovementStick` | `OT_PAD_STICK` = `none`, `left`, `right` | standalone_platform.cpp |
| Camera stick | `[Gamepad] CameraStick` (default on, also for a file without the key), `CameraMode` (0 spring back; 1 stay is not offered yet), `CameraSensitivity` (1 to 9, default 5), `CameraInvertX`, `CameraInvertY` (default off) | `OT_FREELOOK` = `spring` / `stay` (unset: off), `OT_FREELOOK_STICK` = `left` when the movement stick is the right one, else `right`, `OT_FREELOOK_SENS`, `OT_FREELOOK_INVERT` = `x`, `y`, `xy` | standalone_freelook.cpp; runtime/free_look.hpp |
| DirectInput support (slow) | `[Gamepad] DirectInput` (default off: on some PCs SDL's DirectInput device scan held the launcher's and the game's start for about 20 s each; Xbox, PlayStation and Switch pads use SDL's other drivers) | `SDL_JOYSTICK_DIRECTINPUT` = `0` while off (SDL's own hint; the launcher sets it for itself before `SDL_Init`) | main.cpp, SDL |
| Autokick, vibration | `[Game] Autokick`, `Vibration` (0 off, 1 on, 2 leave) | `OT_AUTOKICK`, `OT_VIBRATION` | standalone_options.cpp; rumble: standalone_host.cpp |
| Vehicle sounds (no menu entry) | n/a, always on | `OT_VEHICLE_SOUND_FIX` = `1`: cars (and platforms, script objects) that share a looping sound no longer restart it every frame (NYC, Philadelphia); unset = retail's stutter, which is how every gate runs | standalone_audio.cpp |
| Retail fixes (no menu entry) | n/a, always on | `OT_RETAIL_FIXES` = `1`: the retail game's own mistakes corrected. The polygon arena is the enlarged, padded one (4 times retail's, as with a fog or detail distance of the player's): at retail's size several writers test only that the cursor is not past the end and then write up to 0xc0 bytes past the block into the game's heap, and a full arena stops the program; the enlarged one drops a polygon that does not fit and logs it once per level. Unset = retail, which is how every gate runs (`OT_POLY_BUFFER=1` still forces retail's arena) | runtime/host_options.hpp `retail_fixes`; standalone_options.cpp |
| Unlocks | `[Game] UnlockCheats`, `UnlockMovies` | `OT_UNLOCK` = `cheats,movies` | standalone_options.cpp; movies: runtime/host_options.hpp. The game also takes `levels` and `skaters` (the scripts and census runs use them); the launcher has no switch for them, as a quick start opens both itself and PLAY keeps the career as earned. `decks` (no setting; the texture census's Skate Shop runs) makes every character own every deck |
| Starting camera | `[Game] DefaultCamera` (0 first position, shown as Default (close); 1 second, Alternate (far)) | `OT_CAMERA` = `2` (unset: the first) | standalone_options.cpp; runtime/host_options.hpp |
| Grind balance meter (Display > HUD) | `[Game] GrindMeter` | `OT_GRIND_METER` = `1`: a horizontal bar above the trick names while a skater grinds, its marker at the rail's balance (`+0x2ef0`, a bail at the ends). It is the PlayStation game's meter: the PC game ports its drawing function (`Panel_BalanceLR`, `0x0048abf0`) but never calls it. Not drawn with the HUD hidden or paused; unset = retail, which is how every gate runs | core_display.cpp (`CoreKit::display`); runtime/host_options.hpp |
| Sound levels (Audio) | `[Sound] MusicLevel` (0..10, default 5, the game's stock), `SfxLevel` (0..10, default 10) | `OT_MUSIC_LEVEL`, `OT_SFX_LEVEL`: the game's own Options > Sound levels start there every launch, after Options_Init and after a loaded save (the save image's copies too, which the pause menu's Sound screen reads and sets the music from as it closes); the movies' sound follows the music level | standalone_options.cpp, standalone_movie.cpp |
| Custom soundtrack (Audio) | `[Sound] CustomMusic`, `MusicShuffle`, `MusicIncludeDefault` (all default 0), `MusicFoldersOff` (the packs switched off, `\|` between their names) | `OT_CUSTOM_MUSIC` = `1`, `OT_MUSIC_DIR` = `<install>\Mods\Music`, `OT_MUSIC_FOLDERS_OFF`, `OT_MUSIC_SHUFFLE` = `1`, `OT_MUSIC_DEFAULT` = `1`; all unset when it is off = retail, which is how every gate runs | standalone_music.cpp, standalone_movie.cpp (`start_movie`), kit_dll.cpp (the level loop's mark); the folder scan: src/launcher/music_library.hpp |
| Song title (Display > HUD) | `[Sound] MusicNowPlaying` (default 0, off; the key stays in `[Sound]` for saved settings) | `OT_MUSIC_NOW_PLAYING` = `1` (unset = off = retail and every gate), whether or not the custom soundtrack is on | standalone_music.cpp (`kGameSongs`, `music_choice`) |
| Quick start (Quick Start) | `[Game] QuickMode` (0 free skate, 1 single session, 2 goals speed run, 3 competition), `QuickLevel`, `QuickSkater`, `QuickLook` (0 A .. 3 D), `ShuffleLevel` (the Level row's Shuffle box: any level; a Goals Speed Run picks among the levels with goals), `ShuffleSkater` (the Skater row's Shuffle box: any skater but the four custom rows and any of that skater's styles, the Skater and Style dropdowns greyed), `SpeedRunCash`, `QuickTrickSet` (a set of `Config\TrickSets.ini`, empty: each skater's own; "Trick sets" below); the home page's Free Skate, Single Session, Goals Speed Run and Competition buttons start the game (Career never does, and no quick start is stored) | `OT_QUICK_START` = `level[,skater]`; `OT_QUICK_MODE` = `single`, `speedrun`, `competition` (else free skate); `OT_QUICK_LOOK` = `0`..`3`; `OT_MAX_STATS` = `1` (always with a quick start: every stat at 10); `OT_SPEED_RUN_CASH` = `1` (a speed run only: to 100%); `OT_QUICK_TRICKS` = the set's binding block in 106 hex digits (all only with a quick start). The two career sessions: "Goals Speed Run and Competition" below. A quick start also opens every level and skater (`OT_UNLOCK` levels and skaters) and is kept away from the save file and the shell (see "Quick start" below) | standalone_options.cpp; the menus: runtime/host_options.hpp (`quick_play`), front_screens.cpp, front_update.cpp, front_update_late.cpp; the save file: standalone_userdata.hpp (`user_file_locked`) |
| Atmosphere (Quick Start, "Experimental") | `[Atmosphere] TimeOfDay` (0 Default (off): the game's own picture; 1 Morning 7.0 h, 2 Midday 12.5, 3 Sunset 18.5, 4 Night 23.5; 5 Day to Night Transition: Morning to Night over the run, below), `DayLength` (2..30 minutes, default 10, on Settings > Advanced: Day to Night's morning to night in Free Skate; a Goals Speed Run's day is always 2 minutes, `day=120`, and goes round after), `ShuffleTimeOfDay` and `ShuffleWeather` (the rows' Shuffle boxes: any of the choices, Default too for the time of day, never Default (off) for the weather (from 2026-12-03; the Split Screen's the same), the dropdown greyed; each Quick Start button picks again from the launcher's own random number (`shuffle_quick_start`, on the launch's copy: the stored choices are kept), a restart in the game keeps the run's picks, and the page shows the last picks under the buttons), `Advanced` (once the home page's fold of the finer rows; still read and written, unused: they are on Settings > Advanced now), `Weather` (0 Default (off): no weather added, the sky as the game has it (the engine's `clear`), 1 Overcast, 2 Rainy, 3 Snowy, 4 Sunny: none contradicts the time of day (Sunny's warmer, deeper, clearer light goes with the daylight, `atmosphere::daylight`: full by day, less through the sunset, none at night, where it is a clear night with its crickets); the engine knows the same five), `WeatherIntensity` (0..10, tenths, default 5: 0.5 is a little lighter than the scale's old 0.1, the drop count goes with the square) and `WeatherWind` (-10..10, tenths; both rows shown with Rainy or Snowy, for tuning the look before they are fixed), `WetGround` (0..10, tenths, default 10, the row shown with Rainy) and `SnowCover` (0..10, default 10, shown with Snowy): how strongly the open ground answers the weather, 0 off; `WeatherSound` (0..10, default 10): W7's sound, the crickets of a clear night with it (the `Crickets` switch was taken out 2026-12-03; an old file's key is ignored); the two dropdowns sit under the Quick Start page's "Experimental" heading and reach the game only for a Quick Start button, never for PLAY or Career; the Split Screen page has a pair of its own (`[SplitScreen]`, "Split Screen" below), with the Advanced tab's rows shared | `OT_ATMOSPHERE` = `hour=19.5,weather=rain,intensity=0.5,wind=0.0` (`weather=` clear, overcast, rain, snow or sunny) (Day to Night: `hour=7.0,...,pass=day,day=<DayLength in seconds>`, 120 for a Goals Speed Run; `hour=own` for the game's own picture, which any hour 0..24 replaces; `intensity=` 0..1 and `wind=` -1..1 are added by the launcher with a weather chosen, `wet=` 0..1 with rain and `cover=` 0..1 with snow (both 1 when absent); `moon=full|real` (the real date's phase by default), `rare=off` for a plain sky without the shooting star; `sound=` 0..1, added only when not the default (the engine still reads `crickets=off`; the launcher no longer sends it): W3 draws a sun, moon, stars and a horizon glow at an outdoor level with an hour set, and fades the skater's shadow with the sun), unset for "Default" with a clear sky and for every PLAY launch. **Day to Night** (`atmosphere::day_progress`, `pass_hour`, fed once a scene by `DrawKit::atmosphere_scene` before the grade): the hour goes from 7.0 to 23.5. A run whose clock counts down (game mode not 2 or 4, the no-time-limit word `0x0056a89c` 0, the count-up byte `0x029da3a4` clear) follows its time left, the player-one skater's (`0x0056a960`) `+0x2cc8` less the animation clock, over the most time left seen since the run began, and holds at night after it: the Single Session's two minutes; in a contest (game mode 1, the level record's `+0x48` set) the three heats are one day, heat `0x0055fe28 + 0xf4` taking its third. Any other run (Free Skate, the Goals Speed Run's clock that counts up) takes `day=` seconds of the game's time (the pause holds it) and goes on round, through the small hours back to morning at the same pace. A new run or level (the run clock falling back) starts at morning again; the hour keys nudge the passing hour, and the nudge is dropped at a restart. In the game: the level's world draws carry the vertex light before the fog and a class (world, sky, skater) to the video, whose second shader program grades it per pixel by the clock (docs/plans weather.md, W2); the sky's clear colour and the fog colour follow the clock; the game's memory is read, never written. W5, weather: overcast, rain and snow grade the light (greyer, darker, snow a little brighter; Clear cannot clear a level's painted overcast sky, Philadelphia's), grey the clear colour and the sky, bring the fog nearer and hide the sun, moon and stars behind the clouds; rain and snow also fall (`runtime/weather.{hpp,cpp}`): 200 to 6,000 drops in a box around the camera, drawn as one alpha-blended list before the 2D layer, depth-tested against the world, each stopped by the first surface below it in the level's cover map (made once per level from the static collision faces in the game's memory, `weather_guest.cpp`: a grid of 128-unit cells with up to six surface heights each, so no drop falls under a roof or a bridge; rain gets splash rings on the ground near the camera). W6, the ground answers it: the video gets the cover map as a texture (`OtHalCover`, once a level) and, on the level's world draws, where no surface of the map is a roof's height (240 units) above a pixel, rain darkens and deepens the paint (walls less), adds the sky's colour at a grazing angle with puddles picked by a slow world-space noise on flat ground and rings where drops land near the camera, and makes the lamps' light shine on it at night; snow turns faces that point up (not steeper than about 40 degrees) white through a noise edge, capped so the paint shows a little, from patches when the level starts toward a blanket over two minutes. The ground under a roof or a bridge stays dry and bare, with a soft edge one cell wide. A level is entered already wet; after rain the ground drains over a minute. The skater, effects and additive glows are left alone. The drops are a function of the game's time and the camera alone (a pause holds them, 30 and 120 fps look the same). Indoor levels (Hangar, Skate Street, Bullring, Heaven, Skate Park, Warehouse) show none of it. `wind` slants along the world's x axis. Live keys with the option on: the Hour back and Hour forward hotkeys (Controls > Hotkeys, `[` and `]` by default) step the hour by half an hour (held: repeat); the Next weather hotkey (`/` by default) steps the weather Default, Overcast, Rainy, Snowy, Sunny and round, live (the drops, the ground and the sound follow; the launcher passes the weather's rows when they are not the defaults, so a weather brought in by the key has them). W4, night lights: with an atmosphere the video also knows the textures that are light sources (a built-in list in `src/hal/sdl/lit_textures.h`: New York's window grids, lamps, neon and shop signs, traffic lights, a car's lights; the player's `Config\Atmosphere\lit_textures.txt` adds a texture with a line `+<key>` and takes one off with `-<key>`, the key being the file name `OT_TEXTURE_DUMP` writes, `#` for a comment; `OT_LIT_TEXTURES` is that file's path, set only for a quick start or a Split Screen with an atmosphere): at an hour set, their bright texels keep the art's light through the dark and gain a little, a car's headlights are dimmed off in daylight on a level whose art is not at that hour, and the lit faces light the ground and the skater near them (the nearest eight, a soft pool of 650 world units). W7, sound (`runtime/weather_sound.{hpp,cpp}`, `standalone_ambience.cpp`): five loops made by the program on a thread of its own when the atmosphere could make a sound (no files shipped; stereo 16-bit 32 kHz, 7 to 23 s each, of different lengths, made round a circle so each joins its own start): rain's hiss and patter in the open, rain on the roof (a dull rumble, thumps, a drip now and then) under a roof or a bridge (the cover map at nine places within 260 units of the camera) and in an indoor level, wind (some with any weather, more with the Wind row, the rain's or snow's strength; slower and muffled in snow), and a couple of crickets on a clear night in an outdoor level (not Chopper Drop). Skatepark Heaven hears nothing. Each layer follows the mix over 0.8 s (under a roof the rain crossfades), fades out in the menus, holds in the pause menu; the loudness is the mix's times the square of the game's effects level (Options > Sound, `OT_SFX_LEVEL`). The game's own voices are not touched. Log: `ambience:` lines for the loops made and each voice's start and stop; `OT_AMBIENCE_LOG=1` adds each layer's level once a second; `OT_AMBIENCE_DUMP=<folder>` writes the loops as WAV files (`scripts/play/w7/seam.py` draws their seams) | runtime/atmosphere.{hpp,cpp} (the stops, the grade), weather_sound.{hpp,cpp} (W7), standalone_ambience.cpp (W7), draw_kit.cpp (`atmosphere_scene`, `ambience_scene`, the class and the light in `general_polygon`/`emit`), sdl_video_gl.cpp (`kAtmosphereFragmentShader`, `lit_classify`, `lit_harvest`), standalone_video.cpp (`OT_LIT_TEXTURES`), standalone_options.cpp, standalone_platform.cpp (`run_hotkey`) |
| Split Screen (the home page's Together tile, its own page) | `[SplitScreen] Mode` (0 Free Skate, 1 Trick Attack, 2 Graffiti, 3 Tag, 4 Horse), `Level`, `ShuffleLevel`, `TimeOfDay`, `Weather`, `ShuffleTimeOfDay`, `ShuffleWeather` (the page's own pair, as `[Atmosphere]`'s; an old `Layout` key is ignored: always side by side), `Time` (0 One .. 3 Ten Minutes; default Two), `Word` (Horse, 1..10 letters, default HORSE), `P1Skater`, `P1Look`, `P1TrickSet`, `P1Handicap` (-7..0) and the same for `P2`; `[Gamepad] Player1Device` (0 Keyboard and Controller 1, 1 Keyboard, 2 Controller 1, 3 Controller 2), `[Player2] Device` (0 Controller 2, 1 Controller 1, 2 Keyboard), `Keys` (the second key set: "Split Screen" below) | only for the page's Start: `OT_SPLIT_SCREEN` = `mode=4,layout=side,p2=1:0,hcap=0:0[,time=2][,word=HORSE][,tricks=<106 hex>]` (the game still takes `layout=stack`; the launcher no longer offers it), `OT_ATMOSPHERE` from the page's Time of day and Weather, `OT_P1_INPUT` = `keyboard+pad1`, `keyboard`, `pad1`, `pad2`, `OT_P2_INPUT` = `pad1`, `pad2` or `keys:<14 fields>`; with them `OT_QUICK_START` = `level,p1skater`, `OT_QUICK_LOOK`, `OT_QUICK_TRICKS` (player one's set). Every other launch sets the three empty. "Split Screen" below | standalone_split.{hpp,cpp}, standalone_options.cpp, standalone_platform.cpp; runtime/host_options.hpp (`split_screen`), core_display.cpp (`CoreKit::display`, `split_rules`), front_update_late.cpp, front_screens.cpp |
| Score initials (Gameplay) | `[Game] Initials` (three of A to Z or a space, stored in quotes so a trailing space survives; anything else, or empty, leaves the game alone) | `OT_INITIALS` = `XYZ` (empty when unset): written to the remembered initials (`0x0056a408`, the save image's, which the score tables take their letters from, and `0x0055fc5c`, the live C string) at every poll, so each entry starts from them and a letter changed on the entry screen applies to that score only | standalone_options.cpp (`write_initials`) |
| True-colour textures (Graphics) | `[Graphics] TrueColour` (default 1; Enhanced 1, the two Original presets 0); "True-colour textures" below | `OT_TEXTURE_PACK` gets `<install>\Data\TrueColour` after the upscaled folder (a vertical bar between) when ticked and "Texture set" is PC | sdl_video_gl.cpp (several folders) |
| Upscaled textures (Graphics) | `[Graphics] UpscaledTextures` (default 0); the set is made by "Upscale textures..." ("Upscaled textures" below) | `OT_TEXTURE_PACK` = `<install>\Data\Upscaled` when ticked, a set exists and textures are smooth with texture detail on; empty otherwise | sdl_video_gl.cpp (the backend's replacement, T2) |
| Score file | n/a (always on) | `OT_SCORES_FILE` = `<install>\Saves\highscores.tsv`: the game appends every finished career level run, single session, speed run and competition session ("Scores" below); unset (every gate) records nothing | standalone_scores.cpp, score_recorder.hpp; runtime/score_hooks.hpp (front_states.cpp, front_update_late.cpp); the format: src/launcher/scores.hpp |
| Scores in the game (no menu entry) | n/a, always on (an old file's `[Game] ScoresInGame` is ignored) | `OT_SCORES_IN_GAME` = `1` (with the score file): the game's 14 score tables (Options > Leaderboards, the table after a run) show the file's best runs, merged with what the tables hold | standalone_scores.cpp (`fill_tables`), score_recorder.hpp (`merge_table`) |
| Stats file | not a setting (always on, like the scores file) | `OT_STATS_FILE` = `<install>\Saves\stats.tsv`: the game collects the player's stats and appends one line a visit to it ("Stats" below); unset (every gate) collects nothing and reads nothing | the format and reader: src/launcher/stats.hpp; the launcher: `launch_environment` (core/settings.cpp); the game: standalone_stats.cpp, stats_collector.hpp |
| Stats units (Settings > System, Units) | `[Launcher] StatsUnits` = `metric` (m, km, km/h) or `imperial` (ft, mi, mph); with no key the launcher takes Windows' measurement system for the user's region (`region_uses_imperial`, `GetLocaleInfoEx` `LOCALE_IMEASURE`: US units for the United States, Liberia and Myanmar, metric elsewhere), written with the next change of any setting; the System tab's Units row (moved off the Stats page 2026-12-03), saved at once and kept by Reset all | n/a (the launcher's own: the file is always in the game's units) | `distance_text`, `speed_text`, `counter_text`, `lifetime_rows` in src/launcher/stats.hpp (`Units`) |
| Trick tips (no menu entry) | n/a, always passed | `OT_TRICK_TIPS` = `0`: Options > Display Options > Trick Tips starts off at every launch, after retail's Options_Init (`0x00413f70`, which sets it on) and after a loaded save (`0x004165d0`): the live word `0x0055fcc0` (the menu's) and the save image's `0x0056a46c` (which `TrickTips_Show` reads). The in-game option still turns them on until the game closes; unset (every gate) leaves the game's | standalone_options.cpp (`options_after_options_reset`) |
| The game's own menus the launcher replaces (no menu entry) | n/a, always passed | `OT_DISABLE_CONTROLS_MENU` = `1`: Options > Player and Display controls are greyed and answer with the error sound (`0x92`) (`OptionsMenu`, options_menu.cpp). `OT_DISABLE_MULTIPLAYER_MENU` = `1`: the main menu wheel's Multiplayer (row 0 of `0x00534504`, answer `0x27`, the network lobby, which does not work) is put in retail's own state for no second pad: the wedge's colours halved (`MainMenu::wheel_tint`), the cursor still stops on it, and a confirm answers `-1`, the error sound (`MainMenu::poll_to`). Unset (every gate): the game's | runtime/host_options.hpp (`disable_controls`, `disable_multiplayer`), mainmenu.cpp, mainmenu_screens.cpp |
| Frame counter | `[Game] ShowFPS` | `OT_FPS` = `1` (drawn), `log` (to run.txt, with the shortest and longest frame of each half second) | standalone_video.cpp |
| Diagnostics | Debug mode (`OPENTONY_DEBUG`) | `OT_DIAG` = `1`, set by `opentony.exe` only with Debug mode: the FPS log's lines without the counter, and "Diagnostics" below; `OT_DIAG_PROFILE=0` leaves the light profile out, `OT_DIAG_DRIVER=0` the driver's messages | standalone_diag.cpp, diag_frames.hpp |
| Screenshots | always on, no setting (an old `[Game] Screenshots` is ignored); Display > Capture opens the folder | `OT_SCREENSHOTS` = `<install>\Screenshots`, always; the screenshot hotkey (F8) writes a PNG of the render target, resampled to the picture's shape when the target is of another one (the PlayStation preset's 512 x 240 is saved at 4:3, 512 x 384). With the CRT scaling, the curved screen or the dither on, it is the picture as the window shows it instead (`ot_hal_sdl_video_gl_capture_shown`: the present's own pass run once more, no swap, read back at the window's resolution: scanlines, curve and dither are in the file) | standalone_video.cpp |
| Hotkeys (Controls > Hotkeys) | `[Hotkeys] <Name>Key`, `<Name>Mods`, `<Name>Pad`, `<Name>Hold` for Screenshot, Retry, Quit, Fullscreen, HourBack, HourForward, Weather; `PauseOnFocusLoss` | `OT_HOTKEY_SCREENSHOT`, `_RETRY`, `_QUIT`, `_FULLSCREEN`, `_HOUR_BACK`, `_HOUR_FORWARD`, `_WEATHER` = `key,mods,pad,hold` (key a DirectInput code, mods 1 Ctrl / 2 Alt / 4 Shift, pad a mask of SDL gamepad buttons 0..14 and bit 15 / 16 the triggers, hold in ms; `0,0,0,0` unbound; a name not set keeps F8 for the screenshot, `[` and `]` for the hour, `\` for the weather and nothing else; the hour's two and the weather's act only with an atmosphere (a Quick Start with a time of day or a weather) and repeat every 0.2 s while held); `OT_PAUSE_ON_FOCUS_LOSS` = `1` | standalone_platform.cpp (`poll_hotkeys`), standalone_video.cpp; retry and pause: `HostOptions::request`, `FrontScreens::update` |
| Window title | n/a | `OT_WINDOW_TITLE` = `THPSource2` | standalone_video.cpp |
| Intro movies | `[Launcher] PlayMovies` (off in every preset) | `opentony.exe --movies` | opentony.exe |

Defaults of a new file: fullscreen, vertical sync off, pause on a lost focus on, and the Enhanced preset (`default_settings()` holds its values; a new file also
ticks Upscaled textures when the set has been made). **Presets** (the footer's list at the bottom left, `apply_preset` in `core/settings.hpp`) set the look and feel
at once: the Display tab's picture shape, field of view, HUD layout and size, balance meter, song title and frame rate; every Graphics option; the camera stick,
autokick, vibration, starting camera and intro movies. The window's mode and size, V-Sync, the HUD's visibility, the FPS counter, sound, unlocks, initials, controls,
hotkeys and trick sets are the player's, and no preset touches them. **Enhanced** is everything turned up, short of what a driver may not hold: the window's resolution with 2x supersampling, 4x
multisampling, smooth cut-out edges, smooth textures with 16x texture detail, sharp HUD, PSX colour, no fog, the most object detail, High ambient occlusion, true colour
and the upscaled textures once made, on the PC's replacement bitmaps (the PlayStation textures are lower resolution); the window's own shape, the wide view, the HUD at
the edges at the Auto size, 60 fps (every display holds it), the song title, the camera stick, autokick and vibration on. **Original PC** is the game as
it ran: 640 x 480, 4:3, the 4:3 view and HUD at 100%, 30 fps, PC colour and fog, 15-bit textures, no camera stick, autokick and vibration left to the game's menu.
**Original PlayStation** is the console on a TV: 512 x 240 with its own unfiltered textures, colour and fog, the PlayStation dither, CRT output scaling and the curved screen,
otherwise as Original PC. No preset shows the balance meter (it is off in all three; a player can tick it). The backend lowers a supersampling factor the GPU cannot hold (`sdl_video.h`). The list shows the preset the options
match (`preset_of`, the fog compared by the option it shows), or "Custom (not saved)". **Save as...** keeps the preset options under a name in `Config\Presets.ini`
(one section a preset with THPSource2.ini's key names, `write_presets`; a name already there is replaced, a built-in's name is refused), and the player's presets follow
the three in the list; **Delete...** (asks first) removes the player's preset the options match. There is no Save or Revert: every change is written the moment it is
finished (a slider when it is let go, a box when it loses focus): the settings to `THPSource2.ini`, the trick sets to `TrickSets.ini`, and the bindings once no two
conflict (the footer says so until then).

The launcher's tabs: Display (the window, resolution, aspect, widescreen FOV, frame rate, vertical sync; the HUD's layout, size, visibility, the grind meter, the frame counter), Graphics, Audio, Controls (Controller, Keyboard, Player 2 (the Split Screen's), Hotkeys; the keypad's keys read "Numpad 2" for the game's PAD2), Gameplay (skating: autokick, starting camera; game: pause on a lost focus, intro movies; unlocks), System (game files, with the folder cut in the middle when it is long; Appearance: the Theme (Follow system by default, which takes Windows' light or dark mode, follows a change of it while the launcher is open, and is dark when the system cannot say; or Dark, or Light; `[Launcher] Theme` = `system`, `dark` or `light`), Start in console mode, Units (the Stats page's, Metric or Imperial); Diagnostics: Debug mode as "Debug logging", logs, Report on GitHub, the last session; Updates: the check, Check now, what it found; Reset; about), Advanced (the Quick Start weather's finer settings, every row always shown: Time of day: Day length; Rain and snow: Intensity, Wind; Rain: Wet ground; Snow: Snow cover; Sound: Weather sound, which brings the crickets of a clear night). Reset all to defaults (asks first) puts every option of the settings' tabs and the controller, keyboard and hotkey bindings back to their defaults, as a new settings file has them (Upscaled textures on when the set has been made); the game's location, the Quick Start page's choices and trick sets, the update check's setting and the release whose notice was dismissed, and the hand-set `HudMargin` are kept. Like every change it is written at once and cannot be undone. Every row is a label and a control, under a semibold section heading. What an option does is a tooltip, shown while the pointer is on it; an option that cannot be used says why beside itself ("Requires anti-aliasing") instead of only greying out, so no row moves. The page is one column, at most 1180 points wide and centred. Fields, boxes and buttons have a border in both themes. The tabs inside a tab (the Controls pages, the trick pages) are pills; each Controls page has its own reset (Reset buttons, Reset keys, Reset hotkeys). The settings are a page of their own:
the cog at the far right of the header opens them, and the footer's Done (or Esc) goes back.

**Writing the launcher's text.** Every string the player reads (labels, tooltips, notes, empty states, errors) is written like a shipped game's
settings screen, not a manual: one short line, saying what the option does or what to do next, never how it works inside. A tooltip starts with a verb
or is a noun phrase ("Hide the HUD for screenshots and video.", "Random level each Quick Start."); a blocked option says "Requires <thing>"; an empty
state says what fills it ("No speed runs yet. Try a Goals Speed Run from Quick Start."); a stats card that has nothing yet says "Unlocks after <need>.".
No parentheticals with internals, no reassurance tacked on ("Your save is not changed" only where it is the point), no jokes in labels, no subtitles
under page titles unless the page needs one line of orientation. The detail belongs in this file.

**The home page (Quick Start)** is what the launcher opens on (`home_page` in `main.cpp`, `View::Home`), its main menu for everything but the career's own menus. Two
columns (a table in one scrolling area, so the controller's left and right reach both; one column, the ways to start under the form, when it is narrower than 760 points):
on the left the Player (Initials, Skater and Style with Shuffle, the Tricks row and Edit Tricks...), the Level with Shuffle, and the experimental Time of day and Weather
(their finer rows are on Settings > Advanced); on the right the ways to start, as big buttons: **Career** first in steel blue ("The original game, menus
and saves": the game as it starts, at its title screen, with the save; what PLAY was), then the four quick starts in green, Free Skate, Single Session, Goals Speed Run (a
click opens its All goals and Goals and cash under it) and Competition; under them a **Together** heading and the orange Split Screen tile, which opens its page ("Split Screen" below), then a grey Network Play tile (coming soon: greyed, a "Coming soon." tooltip, no keyboard or pad stop). Each quick start shows the chosen level's best at its right from the score file , named for what it
is: "Hangar Best Combo 411,449" for Free Skate, "Hangar High Score 27,770" for Single Session, "Hangar Fastest Time" with the All goals time and the 100% one for the
speed run, "Hangar Highest Rating 87.3" for Competition, the judged total; no initials, and nothing while the level is shuffled). After a game, a **Last run** card sits at the bottom of the left column, under the form (on a narrow window, between the form and the ways to start; moved from the top of the right column 2026-12-03; the controller's left column stop 7): a gold strip down its left edge, "LAST RUN · played 12 min" (from the run's `sessions.txt` line) in small gold capitals, the session's last result in large type with a gold "NEW BEST" pill when it is now its level's best and what it was under it ("Speed run · School II · Tony Hawk"), then under a hairline the runs before it (up to three, newest first, "New best" at the right of one that is) (a Split Screen's: the last round large, the rounds before it and the tally) (redrawn 2026-12-03; `last_card_layout`). The whole card is one button (a click, or A on it, opens Leaderboard on the last run's board); the
round x on its title row (its cross on the pixel grid, centred) puts it away; starting again clears it. The home page has no footer unless there is a status to show (Console mode's hint bar is always there).
**Controller moves on the home page** (`home_nav_fallback`): left from any way to start and right from the end of a form row (Shuffle, Edit Tricks, or the control
when it is the row's only one) go to the other column: the menu's own move first, and when it finds nothing that way within two frames (a row with nothing level beside
it), the item on the other side nearest in height. Up and down stay in their column, row to row by height (the speed run's pair is one row; down from the
bottom row stays put; on the desktop the initials box is reached by the menu's own move, as the focus call would start typing in it). Up from the top row (Career,
Initials) reaches the header. The Edit Tricks page (the Tricks row's button) is a page of its own with a back
arrow and Done. The header's buttons (Leaderboard was High Scores, then Leaderboards, until 2026-12-03) are, from the right: the cog (hidden on the settings), the TV (Console mode; its power menu there), Leaderboard and Stats (the same
size and look) and Trophies (coming soon, greyed, the same width); Trophies, Stats and Leaderboard are on every page, the page's own button lit (pressing it does nothing). The icon and title at the top left go back to the home page from any other
page (a big round back arrow at the far left shows it, the logo and title shifting over, and the group highlights on hover); so do the footer's Done or Back and Esc.
When the game returns after a session that set a new best (`scores.hpp` `new_bests`, a tie does not count), a small gold dot sits at the Leaderboard button's top right
until the page is opened or another run starts, and the button opens that best's board. The Leaderboard page lists the session's runs under its tabs ("This session": up to five, newest first, each with its place on its level) whether or not they made the board. The launcher always waits
for the game and comes back when it ends (the old `[Launcher] CloseOnPlay` is ignored): that is when it reads the run's result, the crash panel and the new scores.

### Supersampling and the downsample

- **Supersampling** multiplies the size of the render target (each side) when the render resolution is Native; PSX and PC ignore it. The factor is lowered
  in steps of 5% until the target fits `GL_MAX_RENDERBUFFER_SIZE` and about 400 MB (width x height x 8 bytes x samples; a fixed budget, not the card's memory, and only the factor is lowered by it: a window-sized target is made whatever it costs); `run.txt` says what it got
  (`video: picture ... rendered at ...`, then `video: supersampling 150% of 1.5`). A target past the driver's limit with no supersampling is clamped to the largest of its shape.
- **The downsample.** A target larger than the rectangle it is shown in is presented through a box filter over each output pixel's footprint (N x N bilinear taps, N the
  footprint rounded up, at most 6), not the bilinear blit, which skips texels above 2x. Smaller targets keep the old paths. The multisample resolve stays a blit and comes first.
- **LOD bias.** With supersampling at factor f the world's filtered textures get a bias of -log2(f) (at most -2), so they are as sharp as at the picture's own size.
- **Smooth cut-out edges.** The game never uses the alpha test: a fence or leaf is a blended texture whose alpha is 0 or 255. With multisampling, a world draw that blends plainly
  (source alpha, one minus source alpha) a texture of that kind with untinted vertices is drawn without blending and its alpha, sharpened around one half, becomes the coverage,
  so the multisampling antialiases the cut-out's edge. Anything else (tinted, translucent, smooth alpha, the 2D layer) is drawn as before.

### How each one works

- **Camera stick.** The stick that does not move the skater swings the camera round the skater (left and right, up and down) and springs back when let go; the
  skater's controls do not change. With the movement stick on the right, the left stick looks; with the left or none, the right one. The look stands down where the
  game owns the camera (end-of-run swing, replays, level intros, bails). Plan and facts: THPS2 `docs/plans/camera.md`.

- **The picture's shape.** The game's screen words (`0x029da394` / `0x029da398`) are 640 x 480. For a wider picture the program raises the width
  (`ot_standalone_set_display`; 16:9 = 854 x 480) before the boot, and the game's own projection does the rest: `M3dInit_SetResolution`
  (`0x00464690`) sets the view's pixel aspect words (`0x00563a6c` / `0x00563a70`) from the screen size. Retail's branch for a wide screen magnifies the view
  (written for displays without square pixels, never reached by a mode retail lists), so `write_wide_aspect` sets both words to
  `1 / sqrt(width / 640)` in 4.12, which keeps the view's height and adds width: **Hor+**, with the same framing as 4:3 at the centre. The view planes
  (culling) follow, being built from the same words. Verified on 16:9: the level at the sides, the same vertical framing.
- **The 2D layer.** The HUD, menus and loading screens are laid out by scaling the PlayStation's 512 columns to the screen width. `DrawKit::fit_flat`
  maps the corners of every 2D primitive (z below the winding threshold, or a general polygon whose reciprocal depths are all exactly 1: the sprite quads of
  `D3D_BuildSpriteQuad`) from the wide screen to a 4:3 area in the middle. A primitive that reaches both screen edges (a fade, a bar) is left alone. The
  mouse is mapped back the same way (`window_to_display`).
- **The in-level HUD's layout (anchor, size, margin).** With any of the three set, `Panel::display` records each element it draws (the score block with the special meter,
  the switch icon, the clock, the balance icon, trick points and names, the SKATE letters, the level message) as the arena range its packets use plus where the game put it
  (`ElementScope`, `host_options().hud_groups`); `DrawKit::walk` tells a packet which element it belongs to and `fit_flat` places the element about one point
  (`place_hud_group`): x' = to + (x - from) x (hud width / screen width) x size, y' = to + (y - from) x size. An element whose point is in the left third of the game's layout
  goes to the picture's left edge (from = 0, to = margin), the right third to the right edge, the top and bottom thirds the same for the height; the middle keeps its place in
  the 4:3 middle, which is where the game put it. So the score and the special meter hug the left edge, the switch icon and the SKATE letters the right, the clock, trick
  names and trick points stay in the centre. Size is about that point, so it grows or shrinks an element away from its edge. Only a layout that uses the picture's width
  (one player, one above the other, or the launcher's Split Screen side by side, each player's HUD within its own half: "Split Screen") is recorded; retail's two players side by side keep the 4:3 layout, and the banner messages (`Mess`) and the menus are not touched. Auto
  is 100% up to 1080 lines and `sqrt(1080 / lines)` beyond (1440: 85%, 2160: 70%, never below 70%) from the window's height (or the display's, for automatic windows and
  fullscreen), fixed when the game starts. The gates set none of it: the 2D layer is retail's.
- **The render target.** `ot_hal_sdl_video_gl_options`: the target need not have the mode's size. Vertices stay in mode pixels, the viewport stretches them
  over a target of any size, multisampled or not; scissors, clears and lines (widened to a mode pixel) follow. `follow_window` remakes the target between
  frames when the window changes. `sharp` scaling is the "sharp bilinear" shader (whole source texels, one blended pixel at the edges).
- **PSX colour.** The PC port sends every vertex colour through its gamma tables and multiplies the texel once. A texture that is still the PlayStation's
  own (a texture record without flags 4 or 8: levels without a replacement bitmap, skaters, fonts) was made for the PlayStation's blend, texel x colour x 2,
  and comes out dark through the PC's. With PSX colour the draw path hands those draws the colour from before the levels and the video doubles it
  (`OT_HAL_DRAW_MODULATE_2X`). Replacement bitmaps keep the PC maths.
- **PSX textures.** The game's own switch (`D3DConfiguredTextureRootEnabled`) is passed over while a level loads (texture mode 1), so the option stops
  the loads of `NEWTEX\...` at the file backend: every texture is the level's own.
- **Fog.** `VideoFogYonScale` (`0x005485a0`, the options file's `FOGSCALE` / 100) is replaced after the options are read and kept; "off" is 64 times
  the level's own. The Options menu's slider stops at 500 %.
- **Unlocks.** `AllLevelsOpen` (`0x0056a8e4`, the game's own switch), the hidden characters as `Career::unlock_character` opens them, the cheat list's
  "earned" bytes. Put back at every poll; the career is not written unless the player saves.
- **All movies.** `OptionsScreen::movie_unlocked` (`0x00486910`) answers true for every kind but 3 (the one the game never unlocks) when `HostOptions::unlock_movies` is set.
- **Hotkeys.** Watched at every input poll by the host, never by the game's own bindings: a key (with its modifiers) or a set of pad buttons, either fires; a hold time makes a press too short do
  nothing (Quit defaults to L3 + R3 held one second). Screenshot: the video takes the press at the next present. Fullscreen: `SDL_SetWindowFullscreen` (the desktop's size, not an exclusive
  mode). Quit: the game ends with exit code 0, so the launcher comes back with "ended normally". Retry: sets `HostOptions::request` = 2; the front end's update, in a level, puts the pause menu up
  as Start does and takes the Retry choice on its first frame (the pause set-up and tear-down are retail's own); a request made outside a level is dropped. Pause on a lost focus is request 1: the
  pause menu, nothing more (the pause also holds the sound).
- **The crash panel.** A run that ends as a `CRASH` or a `HANG SUSPECTED` (its line of `sessions.txt`) puts a red panel over the tabs with the recorded reason, a box for what the player was doing
  (written into the run's folder as `what_happened.txt`) and a button that zips the run's folder (`Logs\reports\<run>.zip`, with Windows' `tar.exe`). Without Debug mode the zip is made before the
  panel shows; the note is added to it when the player clicks out of the box, on Dismiss and on either button. Three buttons: **Report on GitHub** (accent coloured), **Show Crash Zip** (re-zips with the
  note and selects the zip in Explorer) and **Dismiss**. Report on GitHub makes the zip (`report_on_github`: the same `make_report`, in either mode), selects it in Explorer (`reveal_in_explorer`) and opens the bug form
  (`kIssueUrl` = `<project page>/issues/new?template=bug.md`, `.github/ISSUE_TEMPLATE/bug.md`) with `SDL_OpenURL`; the player drags the zip into the form. Nothing is uploaded
  from the launcher. System > Diagnostics > Problems opens the same form. `--page crash` shows the panel for a made-up crash (the screenshot mode of the tests).
- **Updates** (`core/update_check.hpp`, `app/update_task.cpp`; System > Updates, `[Launcher] CheckForUpdates`, default on, and `SkippedUpdate`). When the launcher opens (not with
  `--no-update-check` or `--screenshot`) a detached thread runs Windows' `curl.exe --silent --head --proto =https --ssl-no-revoke --connect-timeout 5 --max-time 10
  --output NUL --write-out %{redirect_url} <project page>/releases/latest`: a HEAD request, not followed. GitHub answers 302 with the newest release's page as the address
  (`<project page>/releases/tag/v0.8`); a repository with no release answers `<project page>/releases`, a missing one 404 (an empty address). `tag_from_redirect` accepts only
  an address under the project page whose tag is a plain version (`v` and one to four numbers; "v0.8-rc1" is not), `is_newer` compares it with the running version number by
  number (0.10 is after 0.9). The result is `Newer`, `Current`, `NoRelease` or `Failed` (offline, no `curl.exe`: silent, with no banner). A newer release asks the API once
  more (`api.github.com/repos/<owner>/<repo>/releases/tags/<tag>`, unauthenticated: 60 an hour for an address, and only a newer release asks) for the release's text and the
  package's size (`parse_release`; `plain_notes` takes the Markdown marks out); if that fails the banner just has no notes. `Newer` shows a banner above the page: the notes
  ("What's new in v0.8", a box no taller than 150 points), **Update now**, **Release page** (`kLatestReleaseUrl`) and **Dismiss** (stores the tag in `SkippedUpdate` so the next
  release shows its own); the System page has the same Update now and Release page beside **Check now**, which asks at once, also with the check switched off.
  **Update now** (`UpdateInstall`, only for the launcher of an install folder: `THPSource2.exe` beside `Build\`; a launcher run from a build tree only offers the release page)
  downloads `<project page>/releases/download/<tag>/thpsource2-win64.zip` and its `.sha256` into `Data\Update\` (`curl --location --fail --proto =https --proto-redir =https`;
  a bar from the file's growing size, Cancel stops curl), then refuses the package unless its size is the API's and its SHA-256 is the `.sha256` file's, unpacks it with `tar.exe`,
  and refuses it unless it holds `THPSource2.exe`, `Build\opentony.exe` and `Build\SDL3.dll`. Only then does the banner say it is ready: **Restart and install** saves, starts
  `Data\Update\apply.cmd <pid>` (`update::apply_script`, `start_batch`: `cmd.exe /d /c` with a hidden console; a `DETACHED_PROCESS` start left the script hanging in its
  first `tasklist`) and closes. The script waits for that process to end (60 s at most), mirrors `Build\` and `Licenses\` from the unpacked release (robocopy `/MIR`: the release
  owns them, as `tony release install` does), copies `README.md` and `THPSource2.exe`, deletes the staging and starts the launcher again. `Config`, `Data`, `Saves`, `Mods`,
  `Screenshots` and `Logs` are never named in it. It logs to `Logs\update.txt`; on a failure it writes `Data\Update\failed.txt` and starts whatever launcher is there, which says
  "The last update did not finish" until OK is pressed (the install may be a mix of two versions: extract the release zip over it). A launcher that starts without a failure note
  deletes what an earlier update left in `Data\Update\`. The addresses are built from the project page and a tag that is a version, never taken from an answer; the notes are
  drawn as text and nothing in them is opened. Reset all keeps the check's setting. A release is found by the tag, so `kVersion` and the release's tag must agree, and the zip
  and `.sha256` must be named as `tony release package` names them ("Releasing", docs/BUILDING.md). `--page update` shows the banner and the section for a made-up newer release
  (no request).
  **Testing an update** (nothing newer than the newest release exists to test with): `THPSource2.exe --pretend-version v0.1` compares the newest release with v0.1 instead of
  the launcher's own version, so the real newest release counts as an update and the whole path (API, download, checks, restart) runs against GitHub; `--update-now` then
  does the two clicks itself. Do it on a throwaway install (`tony release install --to DIR`), never the one you play: the update replaces `THPSource2.exe` and `Build\` with the
  published ones. `Logs\update.txt` and the files' hashes against the zip's say what happened.
- **Debug mode** (System > Debug logging, `[Launcher] DebugMode`, off by default; the launcher sets `OPENTONY_DEBUG=1`, `opentony.exe` reads it). On: every run is kept in `Logs\runs` (the newest 100 normal and 200 crashed
  folders) and listed in `sessions.txt`, `crashes.txt` gets the output of every stopped run, `notes.txt` gets a line at each start and end, and the game runs with `OT_TEXTURE_DUMP=Data\TextureDump`
  (every texture it draws, and the census), `OT_TEXTURE_PACK_LOG=1` (run.txt: which textures a pack replaced or missed; a key logged `missed` and then `replaced` got its picture from the worker thread a few frames late) and `OT_DIAG=1` (the frame times by scene, slow frames, scene summaries, the driver's messages, the light profile: "Diagnostics" below). Off: only the active session is logged: `Logs\runs` keeps the session, the one
  before it (`OPENTONY_KEEP_LOGS` has no say) and the newest three crashed ones, `sessions.txt` holds the last run's line only, and there is no `notes.txt`, `crashes.txt` or texture dump. Both modes
  write `run.txt`, `opentony.log`, `input.txt`, `build.txt`, `result.txt` and, on a hang, `watchdog.txt` and `hang.dmp` to the run's folder. A variable already set in the environment (`OT_TEXTURE_DUMP`) still wins.
- **Starting camera.** The in-level camera choice (`0x0056a860`, flipped by the view button in `CoreKit::display`) is reset to 0 as a level starts; with `OT_CAMERA=2` it is reset
  to 1, the second position.
- **Volume.** Attenuation in millibels added to what the game asks of the HAL: effect voices get master x effects (`params_of`), the CD music master x music and a
  movie's sound master x movies (one Bink stream, `BinkSetVolume`). The game's own Options > Sound levels (`0x0055fb3c` / `0x0055fb40`, 0..12) and their mixer words (`0x0052be44` / `0x0052be48`) are set to the maximum once, after the options are read, so a player who never opens the menu hears the launcher's levels; the menu's sliders still move them and multiply with these.
- **Quick start.** The scenario bootstrap's calls (`standalone_scenario.cpp`), with the free skate's mode (2; the single session's is 3, the timed one), the skater's slot, the
  skater's look (the slot's costume and the remembered one, 0 to 3: only a style the row has and has unlocked) and the rules screen's PLAY pressed. The main menu's answer (`0x26`, straight to the level select) sets the mode itself; set only at the level select it was read too late and every quick start was a single session. It watches calls only until the level has launched. Just before the level loads it also starts the CD music on a random level track (the group
  and track words are set to the one before it, as the next-track step moves on from them) and writes 10 into the ten stat bytes of every character's career record (`+0x38`; `SkaterKit::profile_value` reads those, the skater rows' base stats are only the career's starting point).
- **Goals Speed Run and Competition** (`src/hooks/kits/standalone_challenge.cpp`; the runtime's side behind `host_options.hpp` `speed_run`, `judge_level`, `hold_intro`,
  all off in every gate). Both are the career (front mode 1) on the chosen level, through the same bootstrap and the same save lock as the other quick starts.
  The kit follows one call after the launch, `Game_PrepareVideoMasksWrapper` (`0x00469900`): every run's object set-up calls it just before it reads which goals
  and cash the career has (the letters, tape and pickups from `0x00568a24`, the cash icons from `Career_GotMoney`), so the career record (the slot's character,
  never saved) is set there. **The speed run** takes Hangar, School II, New York City, Venice Beach or Philadelphia (`speed_run_level`, the same list in the
  launcher: the contests have no goals, Chopper Drop and Skatepark Heaven none of their own, and Downhill Jam, Skate Park and Warehouse carry Hangar's rows while
  the game hides every item of levels 10 and up). Each run starts with the level's goal word and its two cash words cleared. The clock counts up with retail's own
  count-up mode: the byte `0x029da3a4` set, `SkaterKit::handle_timer` and `Panel::display_holding` take the skater's `+0x2cc8` as the time itself, and every poll
  writes the animation clock (60 a second of game time, still in the pause menu) less its value at the run's first poll in play, plus one (a 0 there stops the
  trick code). A speed run does not pass its goals screen (the other quick starts pulse Enter on it; `standalone_options.cpp` `player_starts_run`) but waits there for the
  player's Play, so the goals can be read, and its clock starts after it (`host_options.hpp` `goals_screen_up`, set while `GoalScreens::goals_run` loops;
  `OT_SPEED_RUN_TEST` keeps the pulse for a headless check). In any quick start the screen's Back sets `quit_to_launcher` rather than leading to the shell.
  `Panel::display_holding` drops the countdown's last-ten-seconds flash and beep, which would come in the first ten seconds. The goals are every goal
  of the level but its "100% Goals and Cash" (type 7), or, started with "Goals and cash", all ten. When the record has them the clock stops, "ALL GOALS 4:05.32"
  ("100% ..." for the 100% run) comes up as a goal message (`Mess_AddMessage` with the career's style), the line is written (`speedrun` or `speedrun_cash`), and
  2.5 seconds later the word is set to 0 with the byte cleared, so the run ends the game's own way; the career run line that end makes is not written. A speed run's end (the
  clock's or the pause menu's End Run) goes as a free skate's does, straight to the end-of-run menu: no statistics screen, no unlock message and no high score entry
  (`FrontScreens::switch_on_end_level`, with `speed_run`, from 2026-12-03: an open-ended run's score would otherwise take a place on the level's table and ask for initials). Retry
  starts again with no goals. **The competition** takes any level 0..12: the level's contest byte (`+0x48`) is set for the session, which gives it the 60-second
  heats, the competition object and its screens; `Competition::judge_score` judges the three contests (Marseille, Skate Street, The Bullring) by their own
  thresholds (`judge_level` -1, as the career does: 50000 / 35000 / 20000, 75000 / 50000 / 25000, 100000 / 70000 / 40000), so a level's board has one set of
  rules, and every other level, Skate Park too (its contest byte is set, its thresholds 0), as The Bullring (`judge_level` 7); on a level whose record has no opening shot (`+0x9c..+0xac` all 0: every level that is not a contest but Chopper Drop)
  `CameraKit::point_mode` holds the shot where its first frame put it, behind the skater, instead of flying in from the world's origin; and
  `GoalScreens::loading_start`, which has a picture only for the three contests and otherwise leaves the screen's lines unset (the goals screen then read address 0:
  retail's own Skate Park contest would too), shows `loadingg.bmp` with the empty lines. Before each heat the record
  gets all ten goals and every cash icon of the level, so no letter, tape, pickup or cash icon appears and no goal message comes (score goals are not checked on a
  contest, count and gap goals test the goal first); at the first heat the level's medal bits are cleared. The kit reads each heat's trick score (`+0x16c`) when
  the judges' screen comes up (status `0x13` / `0x14`), and at the end screen of the third heat (status `0x17`) the player's three judged heats (`0x0055fe28 +
  seat * 0x14 + 0x0e`): the total is the two best, the score the better trick score of the two counted heats, and the medal that of the player's place among the
  eight (first gold, second silver, third bronze, else none: `GoalScreens::comp_results_display` gives it by place), read from the standings' order (`+0xec`)
  once it runs highest total first (each rider's total the two best of their heats; the screen sorts it, and an order in place is one the sort leaves alone, so
  ties come out as the game has them); left or quit before, the place is the number of better totals. A cheat on at any poll of either keeps its line out of the
  file. **The career's own contests** (PLAY, game mode 1 on a level whose contest byte is set, one player) are followed the same way when no quick start session is
  on and the score file is set, and only read: the line goes to the same board (`competition`), with the medal of this place whatever the save already holds. A new record starts at
  another level, or back at the first heat after a written one.
- **Quick play keeps the save file safe.** With `OT_QUICK_START` the player stays in the level and the save file is never written (`HostOptions::quick_play`, off for PLAY
  and for every gate). The end-of-run menu (`FrontScreens::init`, `0x0044be50`) shows Level Select, Update save file, Save Career and Spend Some Cash (a career's line: the speed run and the competition, which would leave for the shell's screens) greyed (CMenu's own "cannot be
  chosen" byte, `+0x26`: drawn at half brightness, the cursor passes over it), and the replay menus' Save Replay the same. The career's "Save Career?" questions after an
  unlock message (statuses 7 and `0xc`) take their No without being shown. The pause menu gets a Quit line after End Run. Quit there ("really quit ?", status 3) or on the
  end-of-run menu ("Are you sure?", status `0x11`, always asked, also where retail's network test would quit at once) sets `quit_to_launcher` on Yes, and the next input poll
  ends the program with exit code 0, as the Quit hotkey does, so the launcher comes back. Behind the menus the file calls refuse to create, write or delete a `*.SAV` or
  `*.PRK` (`user_file_locked`): the memory card's update opens become read-only, `PCcreate`, `PCwrite`, `PCremove`, the C runtime's write opens and `remove` fail, and
  run.txt logs the first refusal. Every level and skater is opened as `OT_UNLOCK` levels and skaters would, which is safe because nothing reaches the career.
- **Custom soundtrack.** Every folder under `Mods\Music` (and the folder itself) that holds a `.bik` file is a pack with a tick box; a RETHAWED music pack works as it
  comes (its `pack.ini` names each file's band and title, `[PackInfo] Name` the pack). The game chooses its tracks as it always does (`redbook_next`, `0x004abcb0`, at a song's
  end, a level's start and on the pause menu's Sound > TRACK line). When it asks the music seam for a level song (`LTIX16`..`LTIX31`) while the level loop
  (`0x0046a3a0`, marked by the resolver) runs, the seam opens the playlist's song in its place: the game's fades, volume and pause apply, and the end of the file is the end of
  the song (`xa_done`). Which way to move is read from the game's own walk: the track before the one it last asked for is a step back, the same one is the same song (a song
  restarted after a cut scene), and anything else is a step on, so TRACK skips through any number of songs (its number shows as `--`: it would name the disc track a song replaced). Shuffle plays a new random order each time round, never starting
  with the song that ended the last. With the game's soundtrack included, its level songs are entries in the same list. Menus, the credits and the level's ambience (`LTIX00`..`09`,
  what plays with the music level at 0) stay the game's. A new song puts its band and title up (Display > HUD > Show song title, with the custom soundtrack on or off) through the game's message layer (`Mess_AddMessage`,
  `0x004736f0`): its own font and its gap messages' pop (`0x00534ec8`), at the bottom left, small, about four seconds, once the level is back on screen (not under the pause
  menu, not with the HUD hidden). The font has letters, digits and a few marks: an accented letter is drawn plain, `&` as AND, anything else is left out. The game's own songs
  have no names in their files; `kGameSongs` names `LTIX16`..`LTIX30` from the soundtrack's published track list, by order (the files' lengths agree with that order: nine
  of the fifteen within three seconds of the list's, the rest within twenty-one). With the custom soundtrack off the seam only reads which level song the game asked
  for (the game's own file still plays) and names it once per level when it changes; the pause menu's TRACK line names the song it lands on.
- **Vehicle sounds.** Retail's emitters of one looping sound share its voice (`Audio_PlaySound` plays a slot on its first buffer). A car out of range asks `Audio_SetVoiceVolume`
  for silence, which stops the voice and clears its "playing" flag; the next car in range sees the flag clear and starts it again from sample 0, so two cars repeat the first
  slice of the sound every frame. PARTYMOD's fix (`sfx.c`) lets only the nearest emitter move the sound. Here the host's voice layer does it without knowing the emitters: per
  slot and tick (frame counter + animation clock) the loudest call wins (the level comes from the distance), and a silent call on a playing loop only mutes it, the stop
  happening when a whole tick passes with nobody wanting the voice. One-shots are untouched.
- **Frame rate.** The game limits a scene to one per two simulation ticks (1/60 s each): `PcSystem::begin_scene`'s wait, the only limiter in a level, is `limiter_ticks`
  of `runtime/frame_pacing.hpp` (2 = retail's 30 fps). 60 makes it 1 (120: half a tick, on the sub-tick clock; realtime waits for the limiter's own deadline with a high-resolution waitable timer, then a yield, and the clock resumes from the deadline); the game's own variable time step (`CoreKit::animation_clock_update`: `AnimationTimeScale`
  `0x0056865c` = the last three frames' ticks x 256 / 6, 128 at 60) keeps speeds the same. In realtime `deliver_tick` then does what the timer callback does with the
  wall clock's elapsed time as the step (both accumulators, the tick words truncated), since 0.96 tick a call would show a 32 ms frame every 0.4 s, and raises the Windows
  timer resolution to 1 ms for `Sleep(1)`. A counter the game keeps in frames must count 30 Hz frames, not frames: `framepacing::frame_count_step` adds
  `0x0056a940` (the game's own "30 Hz frames this frame is worth", 0 or 1 at 60) in place of 1; so far the ollie's charge (`+0x2de8`). The point timer credits
  `(step x share) >> 12` a call, so at 60 a share of 1 (a manual's point a frame) was shifted away: `framepacing::point_credit` carries the half points, and the trick script's
  rate points (command `0x17`) leave out the scale the step already applies. Skater physics (F1.5C): the ground brake no longer scales its acceleration a second time
  (`acceleration_term`), the turn accumulator's per-frame decay keeps its rate a second (`decay_amount`), `scale x N >> 8` clock windows keep N (`clock_threshold`), and a per-frame ease or
  random kick is owed in proportion (`scaled_step`, one grind-balance draw per 30 Hz frame). World objects and effects update on 30 Hz frames only (the gate in
  `CoreKit::game_gameplay_update`); cars and platforms (vtable `0x005194f8`: the Bullring's helicopter, moving and thrown props) are drawn between their last two 30 Hz states
  (`framepacing::motion_state`), their real state put back at the start of the next frame. Menus keep their own two-tick limiters (30 fps). Lockstep is unchanged: one tick a delivery, so one tick a frame.
  **Pacing and input at 60 and 120 (realtime).** The limiter's deadline is waited for at the top of the frame, in `Game_FrameTick`'s delivery, not in `begin_scene` after the
  frame's input and update: a high-resolution waitable timer, then a yield, to the deadline; the frame accumulator is set to it exactly and the clock resumes from it. The
  window's messages are taken after the wait, so the keyboard state the input poll reads is current (SDL's own message loop is off; pads are read at the poll). A loop that
  draws nothing (the menus' limiters, loading) waits for the next whole tick from its third delivery since a scene. 30 keeps retail's order and `Sleep(1)`. `OT_FPS=log`
  prints the shortest and longest frame of each half second (`video: fps 120 (frames 7.10 to 9.60 ms)`) with the game's draws a frame and the GL calls they became (batched: `docs/HAL.md`; `OT_GL_BATCH=0` one call each), then where the frame's time went (`video: frame split`: the game's
  update less the limiter's wait, the game's drawing, the backend's calls by kind, the present and swap, and the GPU's own time from timestamp queries read a few frames
  late, idle gaps included) and the atmosphere's per-frame counts (`video: atmosphere per frame`: draws in its program, GL calls lit by the lamps, program switches, lamp searches, lamps), and the window line is followed by the desktop's refresh rate
  and the vertical sync setting. The launcher warns under the frame rate when vertical sync is not off and the display's refresh is not a whole multiple of the rate
  (`frame_rate_judders`: 120 or 60 on a 144 Hz display).
  `OT_PROFILE=<file>` (diagnosis, not a launcher setting) samples the game's thread about every millisecond, with the stack, and writes the samples at exit;
  `scripts/play/perf/profile.py` names them (`standalone_video.cpp`, `Sampler`). `OT_VIDEO_NORECORD=1` with `OT_VIDEO_DIR` starts the headless video without keeping the frame stream
  (recording it cost a third of the game's update time in a timing run).
- **Rumble.** `PCInput_ActuatorOn` / `Off` (the game's calls, which retail makes through DirectInput) go to the HAL's pad: PARTYMOD's mapping
  (both motors, duration x 66 ms).

## Console mode

The launcher as a full-screen front end for a TV, led by a controller (`set_console`, `rescale`, `hint_bar`, `pad_actions`, `arcade_initials` in `main.cpp`).

- **On and off:** the header's TV button (left of the cog), F11, Alt+Enter, or the controller's View (Back) button held a second (`console_keys`; not while a binding is
  being taken or a box typed in). The window goes full screen, borderless at the desktop's size (`SDL_SetWindowFullscreen` with no mode set); leaving full screen another
  way (Windows' keys, a display change) is back to the desktop window. `[Launcher] ConsoleMode` remembers the mode it was left in, and the launcher opens in it;
  System > Appearance > **Start in console mode** (`[Launcher] StartInConsole`) always opens in it. Reset all keeps the mode it is in.
- **Size:** every size and the text are scaled by the screen's height over 720 lines (1080p 1.5, 1440p 2, 4K 3; never below the display's own scale): the style is made
  again at the scale and Dear ImGui 1.92 draws the glyphs at the size (`style._NextFrameFontSizeBase`, as its own style editor sets it mid-frame).
- **The game:** a game started in Console mode plays full screen: the Display tab's Fullscreen as it is, else fullscreen at the desktop's size (that launch only; the
  saved Display setting is not changed). When it ends the launcher is shown full screen again and raised.
- **The header:** the time (HH:MM) left of Trophies; the TV button becomes a power button with Return to Desktop Launcher and Quit to Desktop (full screen has no close button).
  B or Esc on the home page asks "Quit to Desktop?" (A or Enter quits, B or Esc stays).
- **The hint bar** replaces the footer (always shown, the home page too): at the left the status, or else the focused item's tooltip text (hover tooltips are off
  while a controller leads: `tooltip` writes the focused item's text instead), the settings' Presets on their page; at the right what the buttons do on the page, drawn
  as the last controller labels them (`SDL_GetGamepadButtonLabelForType`: Xbox's coloured A B X Y, PlayStation's shapes, Nintendo's letters; LB/RB, L1/R1 or L/R; LT/RT,
  L2/R2 or ZL/ZR; the menu and view buttons), or as key caps (Enter, Esc, F11) when the keyboard or mouse was used last. The pointer hides while a controller is in use
  and comes back when the mouse moves more than a nudge.
- **The controller's shortcuts** (`pad_actions`, in the desktop window too: the launcher had controller support before): B back to the home page (the quit question on
  it, Console mode only), Y the Leaderboard, Start the settings (again: back), LB/RB the settings' previous or next tab (seven, Advanced the last) or the Leaderboard' board, LT/RT the home page's
  level (not while it is shuffled). None while a list, a box, a popup or a binding's capture is open.
- **Initials** are three letter buttons (as the game's own entry screen): A or a click on one begins, up and down change it (A to Z, then a space; held, it repeats),
  left and right move, A, B, Enter or Esc end; a typed letter sets it and moves on. The menu's own D-pad and arrow-key moves are held off meanwhile.
- **Focus:** the way last started (Career or a quick start) has the controller's focus when the home page comes back (after a game, a page, or entering Console mode), so
  A starts it again.

## Split Screen

Two players on one PC, the screen divided, each with their own keyboard or controller: the game's own two-player modes, which the PC game has but never reaches (its
Multiplayer goes to the network lobby, which stays as it is). The plan and the facts it rests on: the plans folder's `plans/Splitscreen.md`.

- **The launcher.** Under the home page's four quick starts, a **Together** heading and the orange **Split Screen** tile (a chevron: it opens a page). The page (back
  arrow and Done, like Edit Tricks; `View::Split`, `split_page` in `main.cpp`) has its own copies of everything; the home page's form does not drive it. Game: Mode (Free
  Skate, Trick Attack, Graffiti, Tag, Horse, then the new modes Combo Duel and Gap Hunt, with a line on how each is played), Time limit (Trick Attack, Graffiti, Tag and
  the new modes: the game's four), Word (Horse), Level with
  Shuffle; Time of day and Weather (experimental), each with Shuffle, the home page's choices but the page's own (the Advanced tab's finer rows are shared).
  Always side by side (Top / bottom was taken out 2026-12-03); Horse takes turns on one full screen. Player 1 and Player 2: Skater, Style, Tricks (a set of Edit Tricks
  or the skater's own; a set is written to the skater's career record, so with the same skater for both, player one's set is the one both get), Handicap (-7..0, shown as Max
  at 0: every stat starts at 10, as a Quick Start's, and the handicap takes from each; two players' stats are (level + 2 + handicap) x 10 with a floor of 30, so -7 is
  the lowest that still changes them), and what each plays with, with Change... to the Controls page
  that sets it. Start (orange) is greyed while one controller is given to both players. Controls has a **Player 2** page: the device and the **second key set** (up to
  three keys an action; Reset keys gives the arrows and the keypad's tricks, the right-hand half of the game's own keys, so player one keeps W A S D, Space, C, V, B,
  P, O; with both on one keyboard a key in both sets is player two's). Player one's device is a row of the Controller page. The Split Screen is for this launch only:
  no Quick Start mode; nothing is saved.
- **The launch** (`standalone_split.cpp`, `split_level_select`): the quick start's bootstrap, with the mode as the shell's front mode, the two-player byte (`0x00561c70`)
  1 for Free Skate and Horse and 0 for the rest (with it set Trick Attack, Graffiti and Tag go to the network's Host form), player two's slot
  (`SkaterManager_SelectCharacterChecked(skater, 1)`, then the style in slot 1's costume word), max stats (every character's ten two-player stat levels, `0x0053a4fc` + 0x170 a
  character, at 8, the highest any skater has: `OT_MAX_STATS` writes the career records, which only one player reads), the handicaps (`0x0056a2f0` / `+4`), each player's trick set to their own
  skater's record. The game's own skater select and handicap screens are not shown.
- **The draw** (`CoreKit::display`): retail writes layout 0 to the viewport word (`0x0056a928`) every frame, which is what switches the split screen off; with
  `HostOptions::split_screen` it keeps the word `LaunchGame` set: 1 side by side or 2 top / bottom where retail sets 1 (two players, not Horse). Horse keeps 0: it
  has one skater, and a second view of a null player faults.
- **The music** (`CoreKit::game_level_loop`): retail stops the music at the start of a two-player mode's level (game modes 5..9 call `Redbook_Stop`) and never runs its per-frame update (`Redbook_Update`: the fade, the next song); with
  `HostOptions::split_screen` both run as in a single session (`CoreKit::game_display` too), so the music level, the custom soundtrack, Shuffle and Now Playing all apply.
  A two-player game reached any other way keeps retail's silence.
- **The rules** (`CoreKit::split_rules`, in `LaunchGame` where it clears their flags): the time goes to `0x005685fc` and both skaters' `+0x2cc8` with the time
  select's flag `0x00568618` set, so the in-level time select (GStatus `0x33`) is not shown; Horse's word to `0x0056a478`, `0x0055fccc` and the two lengths with
  `0x0056a8c0` set, so the word entry (`0x2b`) is not. Over Two Minutes the end menu has no Watch replay, as the time select would have made it.
- **The round's end.** Trick Attack and Graffiti show the game's GAME OVER (player one's and two's scores, the winner); Enter there goes to the end-of-run menu
  (`front_update_late.cpp` case 0xd: retail leaves for the shell, which a quick play never reaches) with the time select's flag set again. Tag goes to the end menu
  as the game does. Horse's results are its own, between turns. On the end menu Retry plays again (same mode, rules, skaters and level) and Quit comes back to the
  launcher's page; Level Select and Main Menu are greyed.
- **The new modes** (`mode=combo`, `mode=gaps` in `OT_SPLIT_SCREEN`; `split_each_poll` in `standalone_split.cpp`; the plan's SS5 and SS6) are Trick Attack (the
  game's mode 5: its clock, HUD, GAME OVER and end menu) with another measure in each skater's score word (`+0x16c`), written at each poll when it differs and
  again just before each frame's draw (`HostOptions::before_level_draw`, called by `CoreKit::game_display`: the frame's play comes after the poll and adds a landed
  line's points, which the HUD would otherwise show for one frame), so the game's own HUD shows it and its GAME OVER judges it. The HUD's score adds a landed line's
  points (`+0x2a8`) a step a frame after that; with `HostOptions::hud_score_kept` it lets them run out without adding them (the trick's points under its name show as
  ever), or the number would climb and fall back at each landing. Gap Hunt's score block reads **GAPS** (`HostOptions::hud_gaps_label`: text in the messages' copy of
  the tricks font where the SCORE sprite goes; the score font has no letters, it draws bars). **Combo Duel:** the score is the skater's best combo (`+0x178`, the game's own BEST COMBO), so the biggest single
  combo wins. **Gap Hunt:** the score is the number of different gaps the player has landed (`splitrounds::GapCounter`, `src/launcher/split_rounds.hpp`: a gap counts when
  its line lands, as the stats collector reads the trick stack; the same gap twice counts once; a bailed line's gap is lost). A Retry starts both over.
- **The rounds** (`src/launcher/split_rounds.hpp`): each round that reaches the game's results (Trick Attack, Graffiti, Tag and the new modes; not Free Skate, and
  not Horse, whose results come between turns) is a line `round <mode> <level> <p1> <p2> <winner>` in the file `OT_SPLIT_RESULT` names, `Saves\splitscreen.txt`,
  which the launcher empties at each Split Screen start (every other launch sets the variable empty). The home page's **Last run** card then lists the rounds
  ("Combo Duel, Hangar: Player 1 wins, 2,150 to 900", the last four) and, after more than one, the tally. Points, gaps and Graffiti's objects are the round's numbers; Tag
  has only its winner (`0x006a3d48`).
- **Wide pictures:** top / bottom fills the width, each half's HUD anchored to the picture's edges. Side by side (SS4) also fills it: each player's view is half the
  wide screen, where the game lays it out, instead of being fitted into the 4:3 middle (`split_half_view`, `render_presentation.hpp`: neither `fit_viewport` nor
  the part-width views' polygon shift touch a view from one edge to the middle), so each half is wider than 4:3, Hor+ like the one-player view, and its projection
  centre is the half's middle. Each player's HUD (`Panel::display`'s side-by-side cases, recorded with `HudGroup::half`) is placed within its own half
  (`place_hud_group`): squeezed to 4:3 proportions about the half's middle and, with the anchor, held to the half's outer and inner edges. The clock is at the bottom of the divider (Tag's two clocks at the bottom of each half): retail puts it at the top, between the score blocks.
- **Time of day and weather** (`DrawKit::split_view_ends`, `split_view_begins`): the game draws both views in one scene and the camera words hold the second view's when the
  scene starts, so with `split_screen` the backdrop, the sky pass (sun, moon, stars, clouds) and the rain or snow are drawn once a view, at the viewport the walk sets for it,
  from that view's own record (`0x0055f7c8 + 0xa4 i`) and edges (`0x00533fa8 + 0x18 (2L - 1 + i)`), and the video is given the look again with that camera (its lamps and
  wet ground); a view's rain is drawn before the next viewport. The grade is the scene's.
- **Input** (`standalone_split.cpp`, `standalone_platform.cpp`). Port 0 is player one's (the game's own bindings on the keyboard and on player one's controller, which
  the joystick wrapper is filled from); while a player skates (control mode 0), the keys that are not player one's are hidden from the game's chords for the length of
  `PCInput_BuildActionMask`: all of them when player one is on a controller only, player two's set when player two is on the keyboard. After it, port 1's mask is
  player two's: the second key set, or player two's controller read through the game's own `[JOYPAD]` bindings and stick. Horse: the one skater reads port 0 and the
  game copies port 0 to both pads, so on player two's turn (`0x0056a854`) port 0 is player two's. The menus in a level take either player's accept and back. A
  controller's rumble goes to its player's controller. The camera stick is off in a split game. `OT_SPLIT_TRACE=1` prints the words a two-player run goes through
  (`split: poll ...`); scripted input (`OT_INPUT_LOG`) has `pad2` lines for the second controller. Headless: `scripts/play/ss2/shot.py`.

## Trick sets

The game's Edit Tricks is a screen of the career's skater select, which a quick start passes over, so the Quick Start page has its own: the home page's Tricks row chooses a set (or
"Each skater's own (Default)") and Edit Tricks... opens the editor, a page of its own. A set holds what the game's binding block holds
(`re/evidence/functions/trick-database-runtime.md`): a trick for each of the 30 button combinations of the executable's table (`0x00540cb8`) and up to five specials,
each one of the 36 special combinations (`0x00540e30`) with a special trick. One set is used for whichever skater the quick start has; PLAY never passes it and the
career's records are never written in a quick start (the save lock above), so nothing outside the quick start changes.

- **The pages** are the game's: Flip tricks (a direction or a double tap with Flip: 12), Grab tricks (with Grab: 12), Lip tricks (a direction with Grind: 4) and
  Specials, plus Grinds (Up, Up and Down, Down with Grind: 2), a page the game's menu has a label for (`0x0052e7e4`) but leaves out of its list. The tricks each row offers
  are the menu's (`TrickMenu_BuildPageList`, `0x004c21a0`): the flip and grab pages take every flip and grab trick, the lip page the lip tricks, the grinds page the grinds,
  never a special. A special on a combination ending in Grind is a grind or lip special, on one ending in Flip or Grab any other (the game's own rule: the Grind button
  selects scripts that wait for the skater to land a grind, so an air or manual special there would never start); a special trick is on one slot only and a
  special combination holds one special. The game's requirement for the hidden characters' tricks is met by a quick start, which opens every skater, so every trick of
  TRICKS.BIN is offered (105, 54 of them specials); buying does not apply. Each trick shows its base score, "Kickflip (100)", "The 900 (8,000)" (`TrickInfo::points`: the
  word of the first score command, `0x0a`, in the trick's script; the shop's price at `+0x22` is not it), and each section of a list is ordered by it, the most first, then by name.
- **Shuffle**, at the top of each page (`TrickCatalog::shuffle`): every row of the page that has a trick gets another of the page's own kind (Flip tricks only flip
  tricks, though the row also takes grabs; Grab tricks only grabs; lip tricks; grinds), none twice on the page and not the one it had where the list allows. On Specials
  each slot keeps its buttons and gets another special of its kind: an air special (flip or grab) stays air, a grind, a lip trick and a manual stay one; none on two
  slots. An empty row gets a trick, and an empty slot a free special combination and a special of any kind its buttons take: a Shuffle leaves no None. **Clear**,
  beside it, asks "Set every trick on this page to None?" (on Specials, empties every slot). Both are kept at once, like every change (no undo).
- **The data** is the player's own: `core/trick_sets.cpp` reads `Data\Unpacked\data\data\TRICKS.BIN` (made by the first start; until then the row is greyed with a note)
  through the runtime's trick database (`src/runtime/trick_database.cpp`, the same code the game's table builder runs), so the names, the indices and each skater's own set
  ("Start from" and "Use their tricks": `TrickConfig_InitializeCharacter` on the skater's key stream) are the game's. The labels are the launcher's names for the
  actions (Flip, Grab, Grind; the codes 9 to 12 are Circle, Square, Cross and Triangle in the symbol font's order).
- **The file**: `Config\TrickSets.ini`, one section a set; each combination's key (`Up+Flip`, `UpRight+Flip`, `Up,Up+Grind`) names its trick by the database's name (`kickflip`;
  empty: none), `Special1`..`Special5` are `<combination>: <trick>` (`Right,Down+Grab: the 900`). It is written the moment it changes, as the settings are
  (Use their tricks and Delete ask first). A line the game could not take (an unknown name, a trick off its page, a special twice) is listed under the editor and left out.
- **The game's side** (`standalone_options.cpp`, `write_quick_tricks`): with `OT_QUICK_START`, `OT_QUICK_TRICKS` (checked whole: record indices below `0x80` or `0xff`,
  special combinations below 36, each special's two bytes both set or both empty) is written at the quick start's level select, after the skater is chosen, to the binding block
  (`+0xcc`, `0x35` bytes) of all 20 career records and to the alternate block Tony Hawk's third style reads (`0x0056a690`). The level's object set-up builds the player's
  trick table from that block (`CreateObjKit::trick_table_build`, `0x004bcf00`): the skater's other moves (manuals, grinds by direction, the rest of the key stream) stay theirs.

## Upscaled textures

Plan: `docs/plans/textureupscale.md` (THPS2 docs). The game draws a larger picture for a texture whose key (a hash of its texels) has a PNG in
`OT_TEXTURE_PACK` (the GL backend, `sdl_video_gl.cpp`). The launcher makes that set from the dump, by each key's class in the class table (`world` or `2d`):

    THPSource2.exe --upscale-textures [--model3d NAME] [--model2d NAME] [--scale 2|4] [--alpha model|bicubic] [--keys FILE]
                            [--dump DIR] [--table FILE] [--out DIR] [--tool EXE] [--models DIR]

`NAME` is a model in `--models` (`NAME.param` + `NAME.bin`, run by the ncnn tool over a folder at a time), `nearest` (built in, no tool) or `none` (that class is
left out). Defaults (the person's pick, T4.5): `ultrasharp-4x` for the world, `nearest` for 2D, the model's alpha, 4x, `Data\TextureDump`, `Data\Upscaler\texture_classes.tsv`, `Data\Upscaled`,
`Data\Upscaler\upscayl-bin.exe`, `Data\Upscaler\models`. Progress goes to the console it was started from and to `Logs\upscale.txt`; the exit code is 0 when
every selected texture was written. It opens no window and makes no SDL call.

The pipeline is `core/upscale.cpp` (portable; PNGs through `core/png.cpp` on zlib), natively tested by `opentony_upscale_test` with a stub model. Per texture:
world textures under 16 a side are left out (2D ones never are); transparent texels take their neighbours' colours (bleed); a 16-texel border is added (tiled for a
texture drawn wrapped or of unknown wrap, edge-repeated for a clamped one); each class goes through its model in batches of 400 (colour as RGB); the border is
cropped; 2x is the mean of 2 x 2 of the 4x result; each original texel's area gets the original's mean colour back (models drift); a world texture's alpha goes
through the model as a grey picture (or bicubic), a 2D texture's by nearest (a glyph keeps its outline). `stamp.txt` names the tool (file name and size), both
methods, the scale, the alpha method, the pipeline version and the class table's hash: a run under the same stamp skips what is there (a stopped run resumes),
another stamp removes the old set first. The launcher's button runs it after the download and the census (below).

With "sharp menus and HUD" on, a replaced 2D texture is snapped to its picture's texels, not the original's (`u_sharp` takes the real size).

**The button** (T5; `app/upscale_task.cpp`, `core/upscale_setup.cpp`). Graphics > "Upscale textures..." opens the Upscale Textures window: the status (the upscaler
installed or not, the game textures found, the upscaled count and MB), the scale (4x for 1440p and 4K, 2x for 1080p, with the disk estimates of T4.5, about 710 MB
and 180 MB; "Recommended for your display" on 4x when the launcher's resolution, or the desktop's, has 1440 lines or more, else on 2x, and with no set yet the
window opens on that one), the components (the tool and the chosen world model, their licences, the download size), Start (Update once a set exists)
and Delete. Start runs, in the task window with its progress bar (download MB, census step of 168, textures upscaled of the run's total, from the
pipeline's `progress` callback) and Cancel:

1. **Download** what is missing into `Data\Upscaler` with Windows' own `curl.exe` (the zip unpacked with `tar.exe`, `LICENSE-upscayl-bin.txt` kept beside it),
   each file checked against its pinned size and SHA-256; a wrong one is deleted and named.
2. **The census**: every run of the shipped recipe (`re/config/texture_census.yml`, 168 runs: every level in both texture modes, every skater and look, the
   menus), `Build\opentony_spike.exe` started directly with no window (`OT_TEXTURE_DUMP` and no `OT_VIDEO_SDL`: recorded-only video), a lockstep clock and the
   session limit, each run into `Data\TextureDump\runs\<name>\` with its own empty saves and config folder (a career run never touches `Saves\` or the player's
   options), several side by side, the environment the launcher's own minus every `OT_` / `OPENTONY_` variable (`run_isolated`). A run that writes `session.done`
   and does not exit is ended 15 s later (seen under Wine since T3); one that runs 20 minutes is ended and counted failed. The runs' dumps are merged into
   `Data\TextureDump` (a dump there already, from Debug mode, is kept; a known key's use, wrap and mod2x are widened as `scripts/texture_census.py` merges), then
   `census.done` holds the recipe's hash and `runs\` is removed. A finished census is not run again; a stopped one goes on from the runs it finished.
   A created skater's own textures (its parts, baked from the player's part and colour choices, and its 20 decks) are not in the census and stay original by
   design (decided 12-03: covering the default colours alone would add census runs for every player and still miss any recoloured part).
3. **The pipeline** above, by the person's pick (`re/config/upscaler.yml` `chosen`), with the class table written from the copy compiled into the launcher
   (`Data\Upscaler\texture_classes.tsv`, byte for byte the repo's, so a set made before keeps its stamp).

The recipe, the class table and the pins are compiled in from `re/config` by `scripts/make_upscale_tables.py` (`core/upscale_tables.inc`;
`tests/test_upscale_tables.py` keeps them equal). The same steps from a console: `THPSource2.exe --download-upscaler`, `--texture-census [--game DIR]`
(both into the install's folders; progress on the console and in `Logs\upscale.txt`), then `--upscale-textures`.

**The checkbox** "Upscaled textures" (`[Graphics] UpscaledTextures`, off by default) sets `OT_TEXTURE_PACK` = `<install>\Data\Upscaled` at the next PLAY when a set
exists there (`stamp.txt`) and textures are smooth with texture detail on (mip maps: without them a replaced texture shimmers when minified); greyed with a hint
otherwise. Unticking only stops the game reading the set. When an upscale run finishes the launcher ticks it (when the smooth filtering it needs is on) and says
"Upscaled textures are ready." in the footer. The Original PC and Original PlayStation presets switch it off; Enhanced switches it on once a set has been made. A pack named in the
launcher's own environment (the test `.cmd` files of T2 to T4.5) still wins over the setting.

## True-colour textures

Plan: `docs/plans/graphics2[complete].md`, G5. The PC port's level textures (`newtex\`, 1,458 files) and some skater parts (`newbmp\`) are 24-bit bitmaps, but `TextureKit`
(`upload_rgb_pixels`, 0x004d9310) writes them into a 16-bit 1555 surface, five bits a channel, and the backend stores that as it is. `core/true_colour.{hpp,cpp}` reads each
24-bit bitmap of `Data\Unpacked\data\newtex` and `\newbmp` (up to 256 a side, bottom row first, the key colour R > 0xf7, G = 0, B > 0xf7 written as black with alpha 0), builds the
1555 surface the game builds, takes its key (`src/hal/texture_key_hash.h`: the same hash the dump and the pack use) and writes the bitmap's own 8-bit texels as
`Data\TrueColour\<key>.png`, opaque unless the bitmap has key-colour texels. No dump and no census are needed: the key comes from the file. The GL backend's texture pack then draws
that picture for the texture (the cut-out class is taken from the original, so fences keep their edges). About 1,500 files, 38 MB, 10 s through WSL (a few seconds native); a bitmap
that no level loads (the park editor's and Bullring's unused ones) writes a file nobody asks for.

**The upscaler starts from them.** `upscale::Options::originals`: a `<key>.png` there of the dump's size is the original the pipeline bleeds, pads, upscales and colour-matches
instead of the dump's 15-bit one. The button (`run_upscale_task`) makes `Data\TrueColour` first when it is missing or old and passes it; `--upscale-textures` uses it when it
is current and the dump is the install's. The stamp gets a line `originals true-colour`, so a set made from the dump alone is another set (and is replaced at the next run).

`OT_TEXTURE_PACK` may name up to four folders joined by `|`; the first that holds a key supplies the picture. The launcher passes `<upscaled>|<true colour>`, so an upscaled
picture wins for a key both hold. The set is made at PLAY (the thread that starts the game, one log line) when `stamp.txt` is missing or names another version or another number
of bitmaps; "True-colour textures" is greyed with the PlayStation textures (15-bit at source). Measured: 1,255 keys of the set are keys of the census dump (the rest are textures the
census never loads); in Hangar and NYC (headless, 960 lines) 84 and 63 textures are drawn from it and a frame differs from the 15-bit one by at most 5 of 255 (the cut loses up to 7),
visible as mottling in smooth concrete and sky when the contrast is stretched.

## Scores

Plan: `docs/plans/highscores.md` (THPS2 docs). The game keeps its score tables in the save image, so without a loaded save they are lost. The score file
keeps every finished run instead, with no save: `<install>\Saves\highscores.tsv`, UTF-8, tab separated, one line a run, appended by the game the moment a run
ends and never rewritten. The format, the writer and the reader are one header, `src/launcher/scores.hpp` (standard library only: the launcher and the game's DLL
include it):

    # THPSource2 scores v1
    date	mode	level	level_name	skater	skater_name	initials	score	time_ms	judged	medal	tricks
    2026-11-15 21:04:33	single	12	Warehouse	0	Tony Hawk	AFC	48210
    2026-11-20 18:02:10	speedrun	0	Hangar	0	Tony Hawk	AFC	912400	245320
    2026-11-20 18:20:41	competition	3	New York City	0	Tony Hawk	AFC	151230		1786	gold
    2026-12-01 20:11:05	combo	12	Warehouse	0	Tony Hawk	AFC	24560				7

`date` is local time; `mode` is `career`, `single`, `speedrun` (a Goals Speed Run to every goal but the 100% one), `speedrun_cash` (one to 100%),
`competition` or `combo`; `level` 0 to 12, 13 for a park editor level ("Custom park"); `skater` is the game's character number; `initials` keep their spaces. A speed run's
`time_ms` is its game time and its `score` the trick score when it ended; a competition's `judged` is the judges' total in tenths (178.6), `medal` gold, silver,
bronze or none, and `score` its better counted heat. A combo's `score` is the points of a visit's biggest combo and `tricks` how many tricks it had (a line
without the count still reads, shown "-"). Career and single lines stop at `score`. The column line is read by name, so later versions can add columns
(unknown ones are passed by); a file whose column line has not the last four gets the column line again before its first speed run, competition or combo. A line that
cannot be read (another mode, a level or score that is not a number in range, too few columns, a speed run without its time, a competition without its total) is
skipped and counted; `#` lines are comments. The file is the player's: they may edit or delete it. The memory card's scan of `*.SAV` passes it by.

**What is recorded** (`src/hooks/kits/score_recorder.hpp`, fed by `standalone_scores.cpp`). `FrontScreens::switch_on_end_level` (`0x0044e0f0`) calls a host hook
(`runtime/score_hooks.hpp`, null unless `OT_SCORES_FILE` is set) after it has entered a run of game mode 1 (a career level that is not a contest) or 3 (a single
session) in the level's table of eight: the timer running out, End Run, a quick start's run too. A line is written when the run had one player, a score above 0
(player `+0x16c` at the call, the number the table got), and no cheat on at any poll in a level (status 0 or 1) since the previous run ended: the cheat list
`0x0056a374`, entries 3-6 and 9-16 on when `+2` is not 0, entry 8 (Weight) when it is not 100; STUD (max stats) and the skater unlocks are allowed. A second end with
no play between is ignored (one run, one line). Free skate, contests (their judged result is a competition line instead), two players, the horse game and replays are never recorded here. `run.txt` says why a run was not.
The quick start's speed runs and competitions, and the career's own competitions, are written by the kit itself when they finish (`Recorder::session`, with the
remembered initials: there is no entry screen), and a speed run's own career run ends are not.
**Combos** come from the stats collector (`stats_collector.hpp`, "Stats" below): when a visit to a level closes (the level left, a Retry, the program ending),
its biggest combo (the skater's best line, `+0x178` points, `+0x176` tricks) is written as one `combo` line with the remembered initials (`Recorder::combo`, through
`scores_combo` in `standalone_scores.cpp`), in any mode the collector counts (career, free skate, single session, the quick start's speed runs and competitions
in those modes), unless a cheat was on at any poll of the visit. A checkpoint writes none, so one visit gives one line however long it is.

**Initials.** A run that placed is held until the entry screen's accept (status `0x2e`, a second hook before the place `0x0052bf34` is reset), so the line has the
letters the player chose. If the entry is left another way (the place reset without an accept, the next run ending, the program ending: the window closed, Quit,
the game's exit, `ExitProcess` through the DLL's exit list) the run is written with the letters it started from. A crash loses at most that one held run.

**The game's own tables** (`OT_SCORES_IN_GAME`). The file is read once at the first poll; each table keeps its 16 best runs (and this session's as they are written).
At every poll with no entry going on (the place -1, the status not `0x2e`, no run held), each table already set up (any score not 0) becomes the best eight of its
own rows and the file's runs for that level (career and single together, as the game keeps one table a level; never a speed run or a competition), table rows first on a tie; a run already in the table (the
same letters, skater and score: the game's own insert, or a save that holds it) is not put in twice. So the boot's reset, a new career and a loaded save all get the
file's runs back at the next poll, with no hook on them. Only bytes that differ are written; no game function is called and the random number generator is not
touched. A run whose skater number is not 0..19 or whose score is above `0x70000000` is left out; letters other than A to Z become spaces. Side effects: a career
saved now keeps the merged tables in its `.SAV` (loading it later matches them, nothing doubles); a run must beat the merged table to reach the entry screen, so
fewer runs do than against the game's random default names; those names stay below the player's runs until pushed out.

**The Leaderboard page** (`app/main.cpp` `scores_page`, `View::Scores`; the header's gold "Leaderboard" button or `--page scores`) reads the file when it first opens and again when
the game returns, and always opens on All. Four boards: Scores (career levels and single sessions together, by trick score; the mode is not shown), Speed Runs
(by time, the fastest first; a second row chooses "All goals" or "100%", the two kept apart) and Competitions (by the judges' total, then the trick score; the
medal and the best heat shown; career contests and quick starts together, each level judged by one set of rules). Combos (each visit's biggest combo, by points, with its trick count; a new best on a level flashes the button like the
others: "New combo record! 24,560 on Warehouse"). A speed run's open-ended score, a competition's one-minute heats and a combo are not on Scores. On each board the level list shows All
(the best run of each level, best first; clicking a row shows that level's table and sets the level list to it) or one level's top 10 (`kBoardRows`; the file keeps every run, so a run's place, "#12 of 40", is still counted on all of them) (the 13 levels, and Custom
park when the file has one), with a "Back to All" button beside the list. There is no list of recent runs. The runs of the session that just ended are marked "New". There is no delete: the
file (`Saves\highscores.tsv`) is plain text. The initials are on the home page's Player rows.

## Not done

- PARTYMOD's per-level depth-bias and push-back tables (`gfx_hacks.c`, model-id and texture-checksum lists): they correct z-fighting of PARTYMOD's own
  Vulkan renderer; nothing of the kind has been seen here. Compare against its list if a level shows it.
- Its THPS1 career, and the other mod folder's level sets (THPS1/3/4, Mat Hoffman levels: file replacements plus exe patches that need mapping to the
  Value build).

## The binding rules

The launcher writes only what the game's reader accepts. That reader is `PadInput::load_bindings` (`0x004e4d10`, in
`src/runtime/pad_input.cpp`); a refused file makes it put every binding back to its defaults. The rules follow from that reader, and
`core/bindings.cpp` simulates it on the retail defaults:

- **Key names.** An action has up to three key names, separated by commas with no spaces, matched without regard to case against the
  256-name table at `0x0052eff0`. The launcher reads that table from the player's `THawk2.exe`, or from `opentony\thawk2_static.img`;
  it keeps no game data of its own. Code 3 is named `"2 "`, and `GetPrivateProfileString` trims the trailing space, so the game cannot
  read it back. The launcher refuses that key, as it does any name that comes first under another code.
- **Empty slots.** A slot left out (or written `-?-`) keeps its *default* key, so a binding cannot be cleared by omitting it. A chord
  is read only up to its first empty slot.
- **The "taken" check.** A key counts as taken when another action has it *in a different slot*. Actions read later still hold their
  defaults at that point. Moving a default key (for example `P`, Pause's slot 1) to an action the game reads earlier works only if the
  key is written in the same slot.
- **Spare slots.** The writer fills each spare slot with a repeated key, an empty default, or (only where neither passes the check) an
  inert *filler* key: a name the game knows that no physical key produces (`src/hal/keymap.cpp` never emits it). Fillers are left out
  when reading.
- **Pad buttons.** The `[JOYPAD]` values are button numbers from -1 to 32, none used twice. The standalone reports 12 buttons
  (`standalone_platform.cpp write_joystick`): 0 X, 1 A, 2 B, 3 LB, 4 Y, 5 RB, 6 LT, 7 RT, 8 Back, 9 Start, 10 L3, 11 R3. The d-pad
  and the movement stick move; they are not bindable.

## Checking it

- `ctest --test-dir build/native -R launcher_core` runs the core test (the trick catalog's checks with `build/assets/all-pkr/files/data/TRICKS.BIN`, or `OPENTONY_TRICKS_BIN`). Set `OPENTONY_THAWK2_EXE=<THawk2.exe>` and
  `OPENTONY_DISC_IMAGE=game/THPS2.img` to add the checks on the real exe and disc.
- `THPSource2.exe [--size W,H] [--hover X,Y] --page home|settings|display|graphics|audio|controls|gameplay|advanced|quickstart|speedrun|banner|session|lastrun|scores|combos|stats|stats-levels|...|tricks|specials|system|reset|setup --screenshot shot.bmp` draws the page, saves the
  picture and quits (`home` and `quickstart` the home page; `settings` the settings on Display; `banner` the Leaderboard button's new-best dot; `lastrun` the home page's Last run card with the file's last run taken as the session's; `lastsplit` the card after a Split Screen, from `Saves\splitscreen.txt` as it is; `console` the home page in Console mode's sizes in the window as it is (never full
  screen, not remembered) and `consolepad` as a controller (Xbox) was used last, both with `:<page>` for another page (`consolepad:settings`); `gamepad`, `keyboard`, `player2` and `hotkeys` open that page of Controls; `split` the Split Screen page; `tricks` and `specials` Edit Tricks on its first tab and on Specials; the old `game`, `sound` and `files` still work; `--size W,H` is the window's size, `--hover X,Y` puts the pointer there, so a tooltip can be seen; `reset` shows the Reset all question; `session` the Leaderboard page with the file's last run taken as the session's; `combos` the Leaderboard page on its Combos board; `stats` the Stats page (its Levels); `stats-levels`, `stats-skaters`, `stats-tricks`, `stats-you` its sub-pages).
- `THPSource2.exe --play` starts the game at once with the saved settings. It also works as a desktop shortcut that skips the
  launcher's page.

## Stats

The Stats plan (`plans\stats.md`, in the person's plans folder). One file, `Saves\stats.tsv`, UTF-8, tab separated, that the game only ever **appends** to and the launcher's Stats tab
(S6 to S8) reads. Its first line is `# THPSource2 stats v1`; the first column of a line is its kind, and a reader skips a kind or a column it does not know.

| Kind | Columns |
|---|---|
| `visit` | id, local date and time of the start, mode (`career`, `free`, `single`), level number and name, skater number and name, cheat mark (`1`: the visit adds to the totals and sets no record), seconds skated (to the millisecond), then `key=value` counters (whole numbers; an unknown key is kept) |
| `trick` | visit id, name, times landed, times done switch, times in a line that ended in a bail, times that line's last trick (the last two from S11; a file of S5 has four columns) |
| `record` | visit id, key, value (a whole number, larger is better), optional text. `gap` (value the times, text the name) and `goal` (value the milliseconds of skating into the visit, text `N. the goal's words`) are lists, never records |
| `cells` | visit id, the cell size in game units (582, about 2 m), then a column `cx,cz,ms` for each ride cell (S13) |
| `bails` | visit id, then a column `x,z,d` for each bail: where (game units) and a letter for what the skater was doing (`g` rolling, `m` manual, `a` air, `r` rail, `w` wall, `l` lip) (S13) |

**A checkpoint** is the same visit id written again: the last `visit` line of an id wins, and the `trick` and `record` lines after it replace the earlier ones, so the game can save its
progress during play without rewriting the file. `cells` and `bails` are long, so they come only at the close and every fifth checkpoint: the last line of each kind for an id wins, and a later `visit` line
without them keeps them. The counter `session` is the game start's unix time, shared by the visits of one start. **A session on the page is a sitting** (`sessions`): the visits of one
game start and of the game starts that follow it within 30 minutes of its end (its latest visit's start plus its skating time); every Quick Start is a game start of its own, so an evening of quick
starts is one session. A game start that begins before the one before it begins a new session. A line that cannot be read is skipped and counted
(`File::bad_lines`; a later version's kinds in `unknown_lines`), never fatal. Names are compared without case (`trick_counts`). The code is `src/launcher/stats.hpp`, standard library only, shared by the
launcher and the game's DLL: `parse_text`/`load`, `append` (one checkpoint in one write), and the pure totals (`lifetime`, `by_level`, `by_skater`, `by_mode`, `trick_counts`, `best_records`
with marked visits left out, `visits_per_day`, `sessions`), tested in `core/launcher_core_test.cpp` (`test_stats`). The name `stats.tsv` is not a `*.SAV`, so the memory card's scan passes it by.

**The collector** (S3; `src/hooks/kits/standalone_stats.cpp`, rules in `stats_collector.hpp`, test `opentony_stats_collector_test`). With `OT_STATS_FILE` set, `options_each_poll` hands the game's words to a
`Collector` at every input poll; unset, nothing is installed and nothing is read. It only reads guest memory and never calls a game function. A **visit** is one run of a level loop with one player in career, free
skate or single session (no replay playing, no demo, no net game); a Retry closes one visit and opens another, so each career attempt is a visit. Its seconds are the game's own clock (`0x0056e320`) summed over the polls
that are skating (status 0, both pause words 0), so a pause, a menu or the end screens add nothing and 30, 60 and 120 fps give the same seconds. Counters: `tricks` and `bails` (the growth of the skater's landed and
bailed counters, the ones the game's statistics screen prints), `session`, and the motion (S4): `air_ms`, `grind_ms`, `manual_ms`, `wall_ms`, `lip_ms` (milliseconds in the air, on a rail, in a manual, on a wall, on a lip: each
step of game time between two skating polls goes to what the skater was doing at the first; a bail, from the throw until the skater is up, is none of them), `dist` (the horizontal distance between skating polls,
not bailing, in the game's units; a step faster than 6,000 units a second is a restart or a reset and left out) and `grind_dist` (the whole length on a rail). `record` lines: `longest_grind_ms`, `longest_grind_dist`,
`longest_manual_ms`, `longest_manual_dist` (from 2026-12-03: the whole length of one manual, as `longest_grind_dist` is a rail's), `longest_air_ms` (one unbroken stay; a pause does not break it, a hop to the next rail does: each rail is its own grind), `highest_air` (how far an air rose above where it left the ground, units),
`top_speed` (units a second, held for a quarter second of game time, so a collision's one-poll spike never wins; still written, no longer shown since 2026-12-03: the game's damping caps the speed at about 2,450 units a second whatever the stat, so it read nearly the same everywhere), `biggest_drop` (from 2026-12-03: how far an air fell from its highest point, the take-off counting, to where it landed, in units; it counts once the landing has gone half a second without a bail, so a bailed drop counts for nothing; a reset in the air is no landing) and `longest_clean_ms` (the most skating between two bails, or a bail and the visit's start or end).
The tricks (S5), from the skater's trick stack (count `+0x2858`, entries of 0x28 bytes from `+0x918`: name, kind, switch), copied at each poll while it holds a line: a landing (the landed counter grew by the line's
length) adds a `trick` line count for each of its tricks (names merged without case, the game's first spelling kept; grinds, manuals and wall rides are tricks too), `lines_landed`, `points` (every point the run's score, player `+0x16c`, gained in the visit; a score that falls back to a new run's counts from 0; since 2026-12-03), `switch` (tricks done switch),
`gaps` (the line's gap entries, and a `record` line `gap` per gap name: value the times, text the name, a list for `gaps_found`, never a record), and the record `longest_line` (most tricks in one landed line, its
first three names as the text). **A bailed line** (S11; the bailed counter moved and the landed one did not) adds one to each of its tricks' bailed column and one to the last trick's bailed-on column (the
trick the skater was doing); when a landing and a bail move at one poll the landed line comes from the copy and the bailed one is not known (it counts in `bails` only). An entry named in square brackets is a gap
whatever its kind (`[TABLE TRANSFER]` comes as an ordinary entry), one in braces a special (`{layback grind}`: the trick scripts' names carry the braces), counted in `specials` as well. `perfect`, `sloppy` (the landing flags), the record `best_combo` (the game's own best line of the level loop: points, and
"N tricks: names" from the statistics screen's text, the Perfect / Sloppy markup cut out) and, in career, `cash` (the growth of the character's all cash earned). Spins are not counted: the game keeps no entry for them.
**Goals and the special meter** (S12): in career, each bit of the goals-got word (`0x0055fd7c`, cleared at the level's start, set when the game gives a goal the career record does not hold yet: a goal already on the
loaded save is never given again, so it has no time) that comes on in the visit is a `goal` record with its words from the level table, and `goals` counts them; `special_ms` is the skating time with the special
meter full (the skater's `+0x2f70`, which drains every frame). **Where** (S13): each step's time goes to the ride cell of the position at its start, in a fixed table of 4,096 cells (no allocation in play), and
each bail adds a spot at the position of the poll before it, up to 500 a visit. An hour over 3,577 cells made a 394 KB file in the test; a level is about 1,200 cells (the Hangar), about 130 KB an hour.
The page shows distances at 291 units a metre (an estimate from the game's gravity), speeds (the average speed) in km/h. A visit is appended when it closes (leaving the level, Retry, the window or the Quit hotkey, the program ending) and, while it is open,
as a checkpoint after each 60 seconds of skating, so a crash loses at most a minute. A visit under 5 seconds with no trick landed and no bail is not written. A cheat on at any poll of a visit marks it. A write that
fails logs one `stats:` line in `run.txt` and the game carries on. `run.txt` shows `options: stats: <file>` when the collector is installed.

**The Stats page** (S6; `stats_page` in `main.cpp`). A "Stats" button in the header, left of Leaderboard (at the right edge on the Leaderboard page, where that button is hidden; hidden on its own page; the back arrow, the header's icon and Esc leave it), opens a page of its own,
like Leaderboard. The file is read each time the page opens and when the game returns. From the top: the sub-pages (the units, m, km and km/h or ft, mi and mph, are Settings > System's Units row, `[Launcher] StatsUnits`; recording is always on, no checkbox), with "N unreadable lines skipped" at its right when the
file has any; a missing or empty file says "No stats yet. Go skate."; **four big numbers** (time skating, distance, tricks landed, bails; distance is a dash until a file has a `dist` counter, as files written before S4 do not); **Lifetime**, a two-column table of
every total in the order of the plan (time, visits, sessions, days played, then the counters it knows (motion, tricks and bails, trick lines and the share that ended in a bail, landings, switch, gaps and different gaps found, cash; Gaps landed adds the gaps an older file kept as trick lines, `[TABLE TRANSFER]`, so it matches the Tricks page), then any other counter by its key, so a later milestone's counter shows with no launcher change). The words and formats are pure functions in `stats.hpp` (`duration_text` "12 h 34 min", `distance_text` at 291 units a metre (km from 1 km, miles from a mile), `speed_text` (km/h), `moment_text` ("3.4 s", a record's time), `counter_text` (a key's number as words: `_ms` milliseconds), `key_label`, `lifetime_rows`, `last_session`), tested
in `test_stats`. `THPSource2.exe --page stats --screenshot x.bmp` draws it.

**Sub-pages and You** (S7). A row at the top, made with `segmented()` as the Leaderboard boards are: **Levels, Skaters, Tricks, You** (the page opens on Levels; You was the Overview, and the Records page is now part of it; History is gone) (each time the page is opened it starts on the Levels grid, `open_stats`, whatever sub-page or level was left open; only a `--page` link opens elsewhere:
`--page stats-levels`, `stats-skaters`, `stats-tricks`, `stats-you` (`stats-overview` too), and a level's or a skater's page `stats-level-N`, `stats-skater-N`; `stats` is the Levels), the
Metric / Imperial switch at the row's right. You, from the top (no big numbers: Lifetime has them): the **style mix** (no archetype title above it on any page since 2026-12-03; `archetype` stays in `stats.hpp`), one stacked bar of the time skated (air, grind, manual, wall, lip, and ground = the
seconds minus the rest, over the visits that have the `_ms` counters; each part's share and time in a legend, the part under the pointer in a tooltip); **four cards**: Home Turf (the level with the most time),
Nemesis (most bails a minute among the levels with 10 minutes or more), Signature Trick (most landed) and Main Skater (most time, its share as "Loyalty"), each saying what it needs when there is no honest answer
yet; **Records**, a tile per personal best as dense as Lifetime's, at most three across so the nine (Longest grind, Furthest grind, Longest manual, Furthest manual, Longest air, Highest air, Biggest drop, Longest clean run, Longest trick line) make a 3 x 3 (the value, the level, the skater and the date; the longest line's tricks in a tooltip; no heading line under it); and **Lifetime**, every total as a tile of its own, laid out as the Records are. The rules are pure functions in
`stats.hpp`, tested in `test_stats`: `style_mix`, `archetype` (a style leads when its share is at least 1.5 times its typical one, air 25 %, grind 7 %, manual 4 %, wall 1.5 %, and 1.25 times ahead of the next
style's lean: Air Junkie, Rail Rat, Manual Merchant, Wall Crawler, else no title (the style bar moves up into its place; it was All-Rounder with a "Balanced: ..." line, then Shredder, then Skater, until 2026-12-03); five minutes of motion first), `home_turf`, `nemesis`, `signature_trick`, `main_skater` (ties to the level or skater played
first), `fun_facts` (only the facts whose numbers exist: the Hangar end to end at about 86 m, running-track laps, air time in songs or feature films, a bail every N seconds, a trick every N seconds, the grinds end to
end against a bus, a pool, a football pitch, the Eiffel Tower or the Golden Gate Bridge, the share of Perfect landings and of tricks done switch, different gaps found). `scripts/play/s7/shot.sh` takes the pictures.

**Levels, Skaters, Tricks, Records, History** (S8 to S13). The Records leave `best_combo` out; trophies are a feature of their own. **Levels**: "Select a level for details." and a card for every level (time, bails a minute, and a row of three
gold tiles: **Score**, the level's best on the Leaderboard score board; **Combo**, its biggest combo in any mode (`level_best_combo`: the visits' `best_combo` records, a cheat-marked visit sets none);
**Speed Run**, the fastest on its Speed Run board (not the cash one), only on the five levels a speed run can be on (`speed_run_level`; elsewhere the tile's place is left blank); a dash where there is none; one never skated is dim, with no tiles; at the top right **COMPLETION**, the level's completion (below) as a whole percent with a thin bar (from 2026-12-03; it was the Gaps Found count, now only on the level's page: `kLevelGapTotals`, read from the retail table by `scripts/play/stats/gap_totals.py`); Downhill Jam, the Skate Park, the Warehouse and a park have nothing to complete, so no badge; at 100% the number and bar turn gold and a gold seal with a tick follows the card's name (`completion_seal`)) that opens its page. Neither the cards nor a level's page carry the Home Turf or Nemesis tag (You's cards still name them), and a skater's card has no Main tag. A skater's card reads its time and points ("6 min, 2.1m points"; the time alone before any visit counted points) and its distance (the style title was taken off 2026-12-03), and has **COMPLETION** at its top right in the same look, their Career as a percent, the seal at 100% (`skater_career`: the goals got with that skater on the five goal levels and a gold at each contest, Marseille, Skate Street and the Bullring, from the scores board's competition runs, `41 / 53`; only what the stats saw, so a career finished before them shows short). **A level's page** (and **a skater's**, the same shape with the levels skated in place of the skaters used):
a breadcrumb, "Levels › Hangar" (the dim tab name a link back to the grid, the chevron drawn; Back and Esc too) (no tag: the Main Skater tag was taken off 2026-12-03; You keeps its Main Skater card); **Completion** first when the page has one (below), time, then on a skater's page **Total points** (below), sessions, distance, and on a level's average speed (Visits was taken off both pages 2026-12-03) (`average_speed`: the distance over the time skating of the visits that count distance; also a Lifetime tile on You, after Distance); on a level, its Top Score, Top Combo and Speed Run tiles (Speed Run blank where `speed_run_level` is false) (as its card; each opens the Leaderboard page on that level's Scores, Combos or Speed Runs board, every goal); the style bar of its visits; the top five tricks (manuals, bonuses, Boneless and No Comply left out, `is_pick_trick`, as the Top ten), Kryptonite (S11; only once there is one, no "unlocks after" line), the skaters used (a level's: the five with the most time there) (a skater's page: no specials list since 2026-12-03), "Gaps found: N / total", the gaps found as tiles as the trick checklists are (the ones not found are not shown; the times in the tooltip) (names in sentence case, `gap_case`: the game writes them in capitals; its acronyms and places kept, "TC's roof gap", "Gutter 2 San Dieguito roof"). The right column opens
on a goal level (Hangar, School II, New York, Venice, Philadelphia), "Career goals: N / 10": all ten in the level table's words (`level_goals`, read by `scripts/play/stats/goal_names.py`), a filled dot for one a skater got, a tick once all 19 skaters have (`stats_mark`), and
"fastest 1:42 · 3 / 19 skaters" for one the stats saw got (`goal_checklist`: the fastest in every mode; the roster is the game's 20 characters but the fourth created skater, 16, which the game never offers: `is_listed_skater`, `skater_count_text`, from 2026-12-03, before which only the 13 pros counted; all named in the
tooltip with who set the fastest), a dim ring for the rest; on a contest level (Marseille, Skate Street, the Bullring) a drawn gold medal (grey before the first) with
"N golds" (or "No gold yet") and "M / 19 skaters" (`contest_golds`: every competition run there with a gold on the scores board, and the different skaters with one, named in the tooltip); a skater's page instead has "Career: N / 53", a row a goal level (a bar and `7 / 10`, the goals still to get in its tooltip) and a contest (the best medal; gold counts), each opening that level's page (a goal already on the career save is never given again, so it stays unticked); under those, its records (from `record_list`, the visit's skater or level and date in a tooltip). "Most bails in a session" and "Marathon" were taken off both pages on 2026-12-03 (`worst_day` and `marathon` stay). **Completion** (a level's or a skater's page, the first big number, the share rounded down, the items in its tooltip): a level's is every gap of the game's checklist found (any skater), every goal got with each of the 19 skaters (10 x 19), and on a contest a gold with each of them (19), each one item (`level_completion`); the tooltip shows over the number as well as its label; Downhill Jam, the Skate Park, the Warehouse and a park have none of those, so no cell. A skater's is their Career (`skater_career`, the 50 goals and 3 golds). **Total points** (a skater's page and card): every point the score gained in the visits with that skater and no cheat mark (`total_points`, the `points` counter), as 999,999, then 1.2m, then 1.2b (`points_text`, rounded down); a dash before any visit counted points (`has_points`: files written before 2026-12-03 have none). **Every tile shows from the start** (2026-12-03): with no stats each tab still draws its cards (under "No stats yet. Go skate."); the Records (You and a page's list, `record_slots`) list all nine, a dim dash and "Not set yet" until one is set; Lifetime has every total, a dim dash for one nothing counted; the level and skater cards show 0%. **The checklists go by the
visits with no cheat mark** (`clean_visits`): a goal, a gap, a trick or a special got with a cheat on ticks, counts and lights nothing (the totals still count the visit).
STUD is not a cheat here either, as on the score boards. The heat map (S13) was taken off the page
(2026-12-03); the collector still writes the cells and `heat_map` / `bail_hotspot` stay. Changing tab (Levels, Skaters, Tricks, You) always opens the tab on its grid, never on a level or skater left open there. **Skaters**: a card each, 19 (no card for the fourth created skater) (the "Crew: N of 20 skaters played" line was taken out 2026-12-03) (time, visits, distance, archetype once earned, signature trick). **Tricks**: four cards (Signature Trick, the
One-Trick Pony index: the top trick's share of every landing (the cards and the top ten leave manuals, bonuses, Boneless and No Comply out, `is_pick_trick`: the last two too much a part of skating itself; a manual links the others and would top every list), a third or more a One-Trick Pony, a sixth a Creature of Habit, else a Mixed Bag; Kryptonite: the trick bailed on most, five times or more; Most
attempted: landed plus bailed, with its landing share), the landings by kind with no heading (the "What you land" line was taken off 2026-12-03: one bar: air, grinds, manuals, lip tricks, wall rides, bonuses such as BIG DROP; gaps are on each level's page, not here; and how many were
specials), two columns: on the left the top ten, each bar the trick's name with "77 times · 94 % landed" at its right (the landing share once S11 counts bails; the switch share was taken off 2026-12-03; a level's or skater's top five show "N times" the same way), then **Specials: N / 54** (`special_checklist`, chips); on the right **Tricks: N / 73** (`trick_checklist`: the list's flip, grab and lip tricks by page (manuals left out), and the 26 grinds,
`kGrindNames`, BS and FS of 13 bases as TRICKS.BIN's grind table names them, matched by name) as chips, a landed one lit with its count in a tooltip (the time with the special meter full and each skater's own specials, `own_specials`, were taken off the page on 2026-12-03; the functions stay). The game's list is TRICKS.BIN through the launcher's trick catalog; a landed name matches a list name word by word without case, marks or a stance
prefix, a list word cut short with a full stop ("impos.") being the start of the landed one. **Records** (on the Overview; since cut to value, level, skater and date): a card per record (value, "held N days", level, skater, date, the line's names for the longest line,
"First X on D, beaten N times since" with every step in a tooltip). Trick names are read in one case (`trick_case`: "360 FLIP" and "360 flip" are one "360 Flip"; "BS"/"FS" in capitals), the game's trick list too. (The History page and the Last session, "Did you know?" and "Who you take where" parts were taken out in a later pass; their functions stay in `stats.hpp`.) Every rule is a pure function in `stats.hpp`
(`level_places`, `skater_places`, `record_list`, `worst_day`, `marathon`, `skaters_used`, `levels_skated`, `skater_level_grid`, `trick_kind`, `trick_split`, `vocabulary`, `one_trick_pony`, `catalog_matches`,
`never_landed`, `catalog_reach`, `trick_checklist`, `special_checklist`, `own_specials`, `goal_checklist`, `specials_landed`, `kryptonite`, `most_attempted`, `landing_rate`, `goal_times`, `heat_map`, `bail_hotspot`, `days_from_civil`, `streaks`, `when_profile`, `when_title`, `weekly_bails`,
`bail_trend`, `record_timeline`, `session_rows`), tested in `test_stats`.


## Diagnostics

With Debug mode on, `opentony.exe` sets `OT_DIAG=1` and the game writes what a performance or troubleshooting question needs into the run's folder, so one played
session answers it without a second run with a timer added (`src/hooks/kits/standalone_diag.cpp`; the rules, testable on their own, `diag_frames.hpp` and
`opentony_diag_frames_test`). It reads the game's words and never writes one, so the run is the same run. `scripts/play/perf/session_report.py <run folder>` sums it up.

- **The FPS log** (the `video: fps` and `video: frame split` lines every half second, as `OT_FPS=log`; "Frame rate" above) without the counter drawn, each `video: fps`
  line ending in `| scene <label>`.
- **Scenes.** What a frame rate is judged against: `menu` (the front end, 30 fps by design), `loading`, a level being played (`School II single`, `Hangar career`,
  `New York City free skate`, with `demo`, `replay` or `(2 players)` when so). From the stats collector's words (`0x0056a8d0` the loop's exit, `0x0056a858` the player,
  `0x0056a898` the level, `0x00533f38` the mode; read through `ot_standalone_scene_words`). A pause is not a new scene: its frames are counted apart (the pause menu
  runs at the menus' 30 fps). A `diag: scene N: <label>` line at each change gives the frame number, the seconds since the start, the scene's first frame (a load ends
  in it) and the memory: the video memory where the driver says (`GL_NVX_gpu_memory_info`: free of total, evictions; `GL_ATI_meminfo`: free) and the process's commit
  charge and peak working set. The video memory is a `glGet`, which waits for the driver's thread, and that thread is 50-120 ms behind just after a load, the very frame a scene changes in: it is read every 2 s in an ordinary frame at least 60 frames into a scene, and a scene line shows the last reading with its age (`read 1.2 s before`). (Asked at the scene change, it made the 50-60 ms "game update" the diagnostics reported after every level's load until 2026-12-01.)
- **Slow frames.** A played frame that took at least twice the median of the last 64 played frames, and at least 16.7 ms (at 120 fps: 16.7 ms; in the menus 67 ms),
  and every scene's first frame over 16.7 ms, gets a `diag: slow frame` line: the game's update (and the limiter's wait), its drawing, the backend's calls (the
  texture calls, textures made and updated, draws), the present and the swap, **the backend call that took longest** (`texture_create`, `draw`, ...), what the
  backend did in it (mip chains, pack pictures, shaders compiled, driver messages, with their times) and the 12 frames before it. At most 60 a scene; the rest are
  counted in the summary.
- **A scene's summary** when it ends and at exit (`diag: scene N end`): the frames and seconds (played, paused), the played frames' median, 95th and 99th percentile
  and longest, how many took over 8.8 ms (a 120 fps frame and its jitter), 16.7 ms and 33 ms; the mean split of a played frame and the GPU's time; the first frame,
  the slow frames, textures made and updated, mip chains, pack pictures, shaders and driver messages in the scene; the memory at its start and its end. A scene of
  under 30 frames with nothing slow gets its first line only.
- **The driver's messages** (`KHR_debug`, or `ARB_debug_output`, which speaks only in a debug context): asked for asynchronously, so the game never waits for them
  (`GL_DEBUG_OUTPUT_SYNCHRONOUS` would take NVIDIA's threaded optimisation away), every severity but the notes (NVIDIA sends a note for each buffer it places). Each
  is counted (errors and performance warnings apart); the first of each kind is printed as `diag: driver message (frame N, <scene>): <type> <severity> #<id>: <text>`.
  The backend sends one message of its own at the start (`marker low #1: THPSource2: the driver's messages reach run.txt`), so a run shows the way works.
  `glGetError` is never asked per frame: it waits for the driver too.
- **The light profile.** The game's thread sampled every 10 ms (`OT_DIAG_PROFILE=<ms>`; the `OT_PROFILE` sampler, "Frame rate" above), each stack counted under the
  scene it was taken in, and written to `profile.txt` in the run's folder as each scene ends (by the sampler's own thread), with a `profile:` line in run.txt giving
  the time the sampling held the game's thread (its own cost) and the leaf's share by module (the game's DLL, the GL driver, ntdll). `scripts/play/perf/profile.py <run>\profile.txt --dir <the Build folder of the same build> --scene "School II"`
  names the functions (the shipped DLLs keep their symbols). `OT_PROFILE=<file>` (every sample, 1 ms apart) replaces it.
- **Which build.** `tony hooks build` writes `build_info.txt` beside the programs (the commit, how many tracked files had changes, the time); the release ships it in
  `Build\`, and `opentony.exe` copies it into every run's `build.txt`, followed by the game's environment: every `OT_`, `OPENTONY_` and `XTR_` variable it ran with,
  the user's profile folder written as `%USERPROFILE%`.

The cost: every frame is timed (the FPS log's timers) and the scene's words are read; the times include it. Measured headless (School II at 120 fps under Wine
and llvmpipe, `perf/compare.py` over the heavy half seconds, two rounds each): the FPS log alone 8.56 and 8.75 ms a frame; the diagnostics without the light profile
8.52 and 8.66, without it and the driver's messages 8.69 and 8.82 (no cost that the noise shows); with the light profile every 4 ms 9.30 and 9.51 (a sample under
Wine suspends the thread through the wineserver, about 0.3 ms), hence 10 ms. On the real GPU (Windows 11, RTX 5070 Ti, School II at 120 fps in a 1280 x 720
window with the texture pack, `perf/windows_rig.sh`, the busy part of a frame by `perf/windows_compare.py`): the FPS log alone 2.72 and 2.72 ms of the 8.33, the
diagnostics 2.96 and 2.76, with the profile every 4 ms 2.97; still 120 fps with 5.3 ms of the limiter's wait left. A sample holds the game's thread about 0.05 ms
there: 0.46% of a scene at 10 ms, 0.95% at 4 ms. Numbers taken with Debug mode on are comparable with each other and with an `OT_FPS=log` run.
