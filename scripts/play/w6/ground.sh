#!/bin/bash
# Weather W6: one level's ground in the weather: the game's own picture, rain with the wet ground off (W5's picture), rain with it, snow with it.
# scripts/play/w6/ground.sh LEVEL TAGPREFIX [FRAME] [HOUR] [EXTRA VAR=value ...]   -> build/w2/<TAGPREFIX>_sheet.png (HOUR: own, or 0..24)
cd "$HOME/THPSource2" || exit 1
level=$1; prefix=$2; frame=${3:-70}; hour=${4:-own}
shift 4 2>/dev/null || shift $#
py=.tools/venv/bin/python
tags=()
for spec in "own:hour=$hour" "dry:hour=$hour,weather=rain,intensity=0.5,wet=0" "wet:hour=$hour,weather=rain,intensity=0.5,wet=1" "snow:hour=$hour,weather=snow,intensity=0.5,cover=1"; do
  name=${spec%%:*}
  $py scripts/play/w2/shot.py "${prefix}_$name" "$level" "$frame" "OT_ATMOSPHERE=${spec#*:}" "$@" | tail -1 | cut -c1-60
  tags+=("${prefix}_$name")
done
$py scripts/play/w2/shot.py --sheet "${prefix}_sheet" 2 "${tags[@]}"
