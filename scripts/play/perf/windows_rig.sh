#!/bin/bash
# Timing runs on the real GPU (Windows), one at a time, from WSL: a windowed copy of the test install beside it (RIG = <test install>/../diagtest: its own
# Build\, Config\, Logs\, Saves\; Data\ a junction to the test install's, which the game only reads), a quick start of LEVEL with the sound off, ended by
# OT_SPIKE_FRAMES, each run's folder copied to RIG/keep/<label> (opentony.exe without Debug mode keeps two).
#
#   bash scripts/play/perf/windows_rig.sh setup                 copy the test install's Build\ and Config\ into the rig (again after each install)
#   bash scripts/play/perf/windows_rig.sh run LABEL [VAR=value ...]   one run (default School II, 9000 frames: about 75 s at 120 fps); e.g. A1 OT_FPS=log, B1 OT_FPS=log OT_DIAG=1
#   python scripts/play/perf/windows_compare.py LABEL ...       the busy part of a frame (the frame less the limiter's wait and the swap) of each kept run
#
# Needs OT_TEST_INSTALL (AGENTS.local.md). The window shows on the desktop. Never delete the rig with rm -rf from WSL: Data is a junction into the test
# install (remove it with `cmd.exe /c rmdir <rig>\Data` first). A run that does not end: taskkill /F /T /PID <opentony.exe> (never pkill -f in a script).
set -u
install="${OT_TEST_INSTALL:?set OT_TEST_INSTALL to the test install (AGENTS.local.md)}"
rig="$(dirname "$install")/diagtest"
win() { wslpath -w "$1"; }
case "${1:-}" in
setup)
    mkdir -p "$rig/Saves" "$rig/Mods" "$rig/Logs" "$rig/Screenshots" "$rig/keep"
    rm -rf "$rig/Build" && cp -r "$install/Build" "$rig/Build"
    [ -d "$rig/Config" ] || cp -r "$install/Config" "$rig/Config"
    if [ ! -e "$rig/Data" ]; then
        cmd.exe /c mklink /J "$(win "$rig")\\Data" "$(win "$install")\\Data" | tr -d '\r'
    fi
    cat "$rig/Build/build_info.txt" 2>/dev/null | head -1
    ;;
run)
    label="${2:?a label}"
    shift 2
    # a batch file of its own (cmd.exe /c with the variables inline loses them to its quoting), started from the rig (a WSL working directory is a UNC path,
    # which cmd.exe refuses)
    batch="$rig/run_now.cmd"
    {
        echo "@echo off"
        echo "cd /d $(win "$rig")"
        for pair in OT_QUICK_START=1,1 OT_QUICK_MODE=single OT_UNLOCK=levels,skaters,cheats OT_FRAME_RATE=120 OT_AUDIO=off OT_WINDOW_MODE=windowed \
                    OT_WINDOW_SIZE=1280x720 OT_ASPECT=window OT_INTERNAL_RESOLUTION=window OT_TEXTURE_FILTER=smooth OT_ANISOTROPY=16 OT_FOG_DISTANCE=off \
                    OT_VSYNC=0 OT_SPIKE_FRAMES=9000 OPENTONY_SESSION_SKIP_MOVIES=1 \
                    "OT_TEXTURE_PACK=$(win "$rig")\\Data\\Upscaled|$(win "$rig")\\Data\\TrueColour" "$@"; do
            echo "set \"$pair\""   # later ones win: OT_QUICK_START=3,1 for New York
        done
        echo "\"$(win "$rig")\\Build\\opentony.exe\""
    } | sed 's/$/\r/' > "$batch"
    while tasklist.exe | grep -qi opentony; do sleep 3; done
    before=$(ls "$rig/Logs/runs" 2>/dev/null | tail -1)
    (cd "$rig" && timeout 600 cmd.exe /c run_now.cmd > /dev/null 2>&1)
    sleep 3
    while tasklist.exe | grep -qi opentony; do sleep 3; done
    last=$(ls "$rig/Logs/runs" | tail -1)
    if [ "$last" = "$before" ]; then
        echo "$label: no new run folder (see $batch)"
        exit 1
    fi
    rm -rf "$rig/keep/$label" && cp -r "$rig/Logs/runs/$last" "$rig/keep/$label"
    echo "$label: $last"
    ;;
*)
    sed -n 2,14p "$0"
    exit 2
    ;;
esac
