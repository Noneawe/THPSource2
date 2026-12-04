#!/bin/bash

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

source $controlfolder/control.txt
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR=/$directory/ports/thps2
DATA="$GAMEDIR/data"
# the bundled dynamic loader under the port's own name, so that Select+Start can find the process
BINARY=thps2.${DEVICE_ARCH}

cd "$DATA" 2>/dev/null || cd "$GAMEDIR"

> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

if [ ! -f "$DATA/ALL.PKR" ] || [ ! -f "$DATA/thawk2_static.img" ]; then
  pm_show_error "Game data is missing in ports/thps2/data/." --title "Game files missing" --type warning
  exit 1
fi

mkdir -p "$GAMEDIR/saves" "$GAMEDIR/config" "$GAMEDIR/mods"

# the game leaves Pause and Camera unbound on a pad (the PC launcher, not used here, binds them): Start pauses, Select moves the camera
INI="$GAMEDIR/config/s.ini"
[ -f "$INI" ] || cp "$GAMEDIR/s.ini.default" "$INI"
sed -i -e 's/^PAUSE=-1/PAUSE=9/' -e 's/^CAMERA=-1/CAMERA=8/' "$INI"

export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export OPENTONY_GAME_DIR="$DATA/" OPENTONY_DATA_DIR="$DATA/data" OPENTONY_PKR="$DATA/ALL.PKR" OPENTONY_MEDIA_DIR="$DATA/"
export OPENTONY_SETTINGS="$GAMEDIR/config/s.ini" OPENTONY_SAVES_DIR="$GAMEDIR/saves" OPENTONY_CONFIG_DIR="$GAMEDIR/config"
export OPENTONY_MODS="$GAMEDIR/mods" OPENTONY_LOG_DIR="$GAMEDIR" OT_SPIKE_CALL=boot
# the firmware's SDL3 if it has one, else the copy taken from the R36S the port was tested on
SDL3DIR="$GAMEDIR/sdl3/"
for d in /usr/lib/aarch64-linux-gnu /usr/lib /usr/lib64; do [ -e "$d/libSDL3.so.0" ] && SDL3DIR="$d/" && break; done
echo "SDL3 from $SDL3DIR"
export OT_VIDEO_SDL="$SDL3DIR" OT_VIDEO_SHOW=1 OT_PACING=realtime OT_FPS=log
export OT_WINDOW_MODE=fullscreen OT_WINDOW_SIZE=640x480 OT_ASPECT=4:3 OT_INTERNAL_RESOLUTION=pc OT_VSYNC=0
export OT_GL_THREAD=${OT_GL_THREAD:-2} OT_REFRESH=${OT_REFRESH:-60} OT_FOG_DISTANCE=${OT_FOG_DISTANCE:-100}

$GPTOKEYB2 "$BINARY" > /dev/null 2>&1 &

pm_platform_helper "$GAMEDIR/lib/$BINARY"

# the pad's A/B and X/Y swapped, for the game only (gptokeyb2 above keeps the firmware's mapping); OT_SWAP_BUTTONS=0 to undo
if [ "${OT_SWAP_BUTTONS:-1}" = 1 ]; then
  export SDL_GAMECONTROLLERCONFIG="$(printf '%s' "$sdl_controllerconfig" | sed -E 's/,a:/,%A:/g; s/,b:/,a:/g; s/,%A:/,b:/g; s/,x:/,%X:/g; s/,y:/,x:/g; s/,%X:/,y:/g')"
fi
echo "pad mapping: $SDL_GAMECONTROLLERCONFIG"

"$GAMEDIR/lib/$BINARY" --library-path "$GAMEDIR/lib:/usr/local/lib/aarch64-linux-gnu:/usr/lib/aarch64-linux-gnu:/lib/aarch64-linux-gnu:/usr/lib:/usr/lib64" \
  "$GAMEDIR/bin/opentony_spike" "$DATA/thawk2_static.img" "$GAMEDIR/bin/opentony_standalone.so" - "$DATA/empty.tsv"

pm_finish
