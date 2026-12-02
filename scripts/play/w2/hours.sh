#!/bin/bash
# the four stops of the clock on one level next to the game's own picture: scripts/play/w2/hours.sh LEVEL TAGPREFIX [FRAME]   -> build/w2/<TAGPREFIX>_sheet.png
cd "$HOME/THPSource2" || exit 1
level=$1; prefix=$2; frame=${3:-60}
tags=("${prefix}_own")
.tools/venv/bin/python scripts/play/w2/shot.py "${prefix}_own" "$level" "$frame" "OT_ATMOSPHERE=hour=own" | tail -1
for stop in "morning 7.0" "midday 12.5" "evening 18.5" "night 23.5"; do
  set -- $stop
  .tools/venv/bin/python scripts/play/w2/shot.py "${prefix}_$1" "$level" "$frame" "OT_ATMOSPHERE=hour=$2" | tail -1
  tags+=("${prefix}_$1")
done
.tools/venv/bin/python scripts/play/w2/shot.py --sheet "${prefix}_sheet" 5 "${tags[@]}"
