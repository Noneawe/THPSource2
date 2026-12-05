# THPSource2 for Linux (x86-64)

[![Upstream: afcurtis/THPSource2](https://img.shields.io/badge/upstream-afcurtis%2FTHPSource2-lightgrey)](https://github.com/afcurtis/THPSource2)
[![Licence: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)
![Platform: Linux x86-64](https://img.shields.io/badge/platform-Linux%20(x86--64)-blue)

**A full decompilation of Tony Hawk's Pro Skater 2 rebuilt into a native modern game, built as native x86-64 Linux programs** [x32|PC|2000] → [x64|Linux]. Any resolution or aspect ratio, up to 120fps, unlimited draw distance, texture upscaling, new game modes and much more. Bring your own copy of the game.

> **This is the Linux fork of [THPSource2](https://github.com/afcurtis/THPSource2).** The `linux-native` branch is upstream's code with a native
> x86-64 Linux build added: the game, its runner and the launcher run as Linux programs, with no Wine and no Windows build involved. It follows
> upstream's `main` by merging it in. For the Windows release, go to [upstream](https://github.com/afcurtis/THPSource2/releases/latest).
> What the Linux build has, and what it does not have yet, is in [docs/LINUX.md](docs/LINUX.md).

<img src="docs/images/enhanced.jpg" alt="THPSource2 Enhanced: New York City in ultrawide, no fog, the skyline in full view">

*Enhanced: 4K, 21:9, 120 fps, upscaled textures, unlimited draw distance, and scaled FOV and HUD.*

<img src="docs/images/gameplay.gif" alt="New free camera control like later games in the series" width="640">

*New free camera control like later games in the series.*

**[Download the latest Linux release](https://github.com/ellisgl/THPSource2/releases/latest)** · Linux, x86-64 (Ubuntu 26.04 or a distribution as
recent: glibc 2.43, SDL 3.4, FFmpeg 8) · or build it from this branch

> **No game files are included.** You need your own copy of the PC game. THPSource2 is a fan project, not affiliated with or endorsed by
> Activision, Neversoft or Tony Hawk. Tony Hawk's Pro Skater is a trademark of Activision.

## The originals, your way

<table>
<tr>
<td width="50%"><img src="docs/images/original-pc.png" alt="The original PC game: 640x480, fog, 4:3"></td>
<td width="50%"><img src="docs/images/original-ps1.jpg" alt="The original PlayStation look: low resolution, dither, a curved CRT screen"></td>
</tr>
<tr>
<td><em>PC preset: 640×480, 30 fps, fog, 4:3.</em></td>
<td><em>PSX preset: 512×240, 30 fps, fog, 4:3 with a curved CRT filter.</em></td>
</tr>
</table>

Both originals are presets in the launcher, so you can still play it exactly the way it was. Every setting can be tweaked, so
you can also keep the look you love and add what you want: a higher frame rate, widescreen, a CRT filter, or anything in between.

## What you get

- **Up to 120 fps, physics decoupled across the board.** Skating, timers and the world all run at the game's own speed, whatever the
  frame rate.
- **Unlimited draw distance.** No fog and no pop-in: the whole level is in view, all the time.
- **Any resolution, any aspect ratio.** Widescreen and ultrawide with the field of view to match.
- **It has never looked better.** Supersampling, anti-aliasing, ambient occlusion and anisotropic filtering.
- **Textures in full colour.** The game's textures are 24-bit pictures that the original cut down to 15-bit colour. THPSource2 draws them
  as they are, and can AI-upscale them from those 24-bit sources on your own PC with one button.
- **Free camera.** Swing the camera round your skater with the second stick, like the later THPS games.
- **Modern controllers, natively.** Xbox and other pads work with no setup; rebind every button and key in the launcher.
- **Your own soundtrack**, with now-playing titles. Drop in `.bik` songs; RETHAWED music packs work as they come.
- **New game modes.** Goals Speed Runs with a clock that counts up, Competitions on any level, and Free Skate or a Single Session as any
  skater, independently of your career save but with centralised high scores.
- **Split Screen.** Two players side by side on one PC: Free Skate, Trick Attack, Graffiti, Tag, Horse, and the new Combo Duel and Gap Hunt.
- **Time of day and weather.** Any level at dawn, midday, sunset or night, or a Day to Night run that passes from morning to night. Sunny, Overcast,
  Rainy or Snowy, with the sound to match.
- **Progress.** Every session is recorded: completion for each level and skater, records, your top tricks, gaps found and career goals.
- **A high score board in the launcher**: scores, speed-run times and competition medals, level by level.
- **The HUD your way.** Scale it, hide it, or add the hidden grind balance meter and a new now playing music visual.
- **Play it as intended.** Original PC and Original PSX presets + a curved CRT screen filter.
- **Fully portable.** Your install becomes a native x86-64 Linux application in one folder: put it anywhere, and settings, saves and mods
  stay with it.
- **Handy hotkeys, all configurable.** Hold L3+R3 for one second to quit the game back to the launcher, F8 for a screenshot, Alt+Enter to
  toggle full screen.

## The launcher

<img src="docs/images/launcher-graphics.png" alt="The THPSource2 launcher, Graphics tab" width="720">

*Every graphics option in one place, with a tooltip for each, and presets to start from: Enhanced, PC or PSX.*

<table>
<tr>
<td width="50%"><img src="docs/images/launcher-high-scores.png" alt="The launcher's Leaderboards page"></td>
<td width="50%"><img src="docs/images/launcher-quick-start.png" alt="The launcher's Quick Start page"></td>
</tr>
<tr>
<td><em>One high score board for every run you finish</em></td>
<td><em>New game modes: straight into a Goals Speed Run, a Competition, a session or Free Skate on any level, as any skater.</em></td>
</tr>
</table>

## Get playing

**From a release.** The release is built on Ubuntu 26.04 and needs a system at least that recent: glibc 2.43, SDL 3.4 (`libSDL3.so.0`) and
FFmpeg 8 (`libavcodec.so.62`, `libavformat.so.62`, `libavutil.so.60`; without them the game runs with no movies and no music), and OpenGL. On
Ubuntu 26.04:

```bash
sudo apt-get install -y libsdl3-0 libavcodec62 libavformat62 curl unzip
tar -xzf thpsource2-linux-x86_64-*.tar.gz -C ~/Games   # makes ~/Games/thpsource2-linux-x86_64
~/Games/thpsource2-linux-x86_64/THPSource2
```

**From source**, for an older or different system (SDL 3.4 is the floor: Debian 13 and Ubuntu 25.x ship 3.2). On Ubuntu:

```bash
sudo apt-get install -y git cmake ninja-build g++ zlib1g-dev curl libsdl3-0 libavcodec62 libavformat62   # or your release's libavcodec/libavformat
git clone -b linux-native https://github.com/ellisgl/THPSource2.git && cd THPSource2
scripts/linux/fetch-headers.sh        # SDL3 and FFmpeg headers
scripts/linux/fetch-imgui.sh          # Dear ImGui, for the launcher
cmake -S src/linux -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux
cmake --install build/linux --prefix ~/Games/THPSource2
```

Then:

1. Run `THPSource2` (the launcher) in the install folder and point it at your game: an installed copy, the disc, or a disc image (`.iso`,
   `.bin`, `.img`).
2. Press **PLAY**.

The first run takes a moment to unpack your game files. After that, your settings and saves stay in the THPSource2 folder. Other
distributions, and running the game without the launcher, are in [docs/LINUX.md](docs/LINUX.md).

**Not on Linux yet:** the launcher cannot update itself: it tells you when this fork has a newer Linux release, and you download it (or pull
this branch and build again), and the Debug mode's diagnostics and profiler
(`OT_DIAG`, `OT_PROFILE`) are off. The texture upscaler needs a Vulkan driver.

**Which copy of the game?** The PC version of Tony Hawk's Pro Skater 2: the Activision Value re-release, or the original 2000 release with its
unprotected `THawk2.exe` (the copy-protected one on the original disc cannot be read). The player's guide, [docs/PLAYING.md](docs/PLAYING.md),
has the details.

## Coming soon

- **Network Play**: two players on two PCs, over LAN and then the internet
- **Split Screen on the full levels**, in place of the game's cut-down two-player versions
- **Trophies**
- **More levels**, and **custom levels**
- **Later-series mechanics**, such as keeping a combo going through a revert
- **Android build**
- **Tougher competitions**
- **An in-game mod menu**

## Something wrong?

If the game crashes, the launcher's **Report on GitHub** button zips the logs (with `zip` or `bsdtar`) and opens the bug report form: drag the
zip in. Nothing is sent for you. The logs are in `Logs/runs` in the THPSource2 folder. By default the last two runs and the last three crashes
are kept; turn on System > Debug logging to keep up to 100.

The button opens [this fork's bug report form](https://github.com/ellisgl/THPSource2/issues/new?template=bug.md). A problem that also happens on
Windows belongs [upstream](https://github.com/afcurtis/THPSource2/issues/new?template=bug.md), with the same zip.

## For developers

THPSource2 is the game's code reconstructed function by function from the retail executable, on a portable platform layer (SDL3). The
Linux build is `src/linux/CMakeLists.txt`, over the OS layer in `src/platform` (the Win32 calls of the shared sources, `dlopen`, `mmap`,
case-insensitive file names); [docs/LINUX.md](docs/LINUX.md) says how it differs from the Windows build. Upstream's own build and tests,
[docs/BUILDING.md](docs/BUILDING.md), [docs/DEVELOPING.md](docs/DEVELOPING.md) and [CONTRIBUTING.md](CONTRIBUTING.md), apply here too.

After merging upstream's `main`, build `src/linux` before pushing: upstream adds Windows-only code (new sources in
`src/hooks/kits/CMakeLists.txt` need adding to `src/linux/CMakeLists.txt` by hand), and only the Linux build shows it.

## Credits

- **[OpenTony](https://github.com/tritao/OpenTony)** by João Matos (tritao). THPSource2 is based on it and continues its work.
- **PARTYMOD for THPS2** by PARTYMANX: the launcher's settings come from it.
- **thps2-tools** by JayFoxRox, the **THPS2 Cumulative Patch** and **thps2-demo-decomp**: research and cross-checks.
- **[@sxdot](https://github.com/sxdot)** ([sxdot/THPSource2](https://github.com/sxdot/THPSource2), another Linux port): the SDL audio fix that lets a sound
  effect play to its end instead of being cut off when its voice is retired (`src/hal/sdl/sdl_audio.cpp`, from sxdot's commit
  [058e512](https://github.com/sxdot/THPSource2/commit/058e512)).
- **SDL3**, **Dear ImGui**, **FFmpeg**, **zlib** and **llvm-mingw**.

The full credits are in [docs/DEVELOPING.md](docs/DEVELOPING.md#credits-in-full), and the licences in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Licence

THPSource2's own code is MIT ([LICENSE](LICENSE)). The licence covers this repository's code only. It gives no right to the game, its data
or its trademarks.
