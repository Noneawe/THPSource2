#!/bin/bash
# Weather W5: one level in each weather next to the game's own picture. scripts/play/w5/weather.sh LEVEL TAGPREFIX [FRAME]   -> build/w2/<TAGPREFIX>_sheet.png
cd "$HOME/THPSource2" || exit 1
level=$1; prefix=$2; frame=${3:-70}
py=.tools/venv/bin/python
tags=("${prefix}_own")
$py scripts/play/w2/shot.py "${prefix}_own" "$level" "$frame" "OT_ATMOSPHERE=hour=own" | tail -1 | cut -c1-40
for w in mist rain storm snow sunny; do
  $py scripts/play/w2/shot.py "${prefix}_$w" "$level" "$frame" "OT_ATMOSPHERE=hour=own,weather=$w,intensity=0.6" | tail -1 | cut -c1-40
  tags+=("${prefix}_$w")
done
$py scripts/play/w2/shot.py --sheet "${prefix}_sheet" 3 "${tags[@]}"
