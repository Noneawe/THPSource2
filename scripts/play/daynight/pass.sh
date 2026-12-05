#!/bin/bash
# Day to Night headless: one level with a 30-second day (the shortest), frames along it next to the fixed hours they should match.
# scripts/play/daynight/pass.sh LEVEL PREFIX   -> build/w2/<PREFIX>_sheet.png (top: passing at frames 120, 900, 1800; bottom: the fixed hour nearest each)
cd "$HOME/THPSource2" || exit 1
level=$1; prefix=$2
tags=()
for frame in 120 900 1800; do
  .tools/venv/bin/python scripts/play/w2/shot.py "${prefix}_pass_${frame}" "$level" "$frame" "OT_ATMOSPHERE=hour=7.0,weather=clear,pass=day,day=30" | tail -1
  tags+=("${prefix}_pass_${frame}")
done
for hour in 7.0 15.0 23.5; do
  .tools/venv/bin/python scripts/play/w2/shot.py "${prefix}_fixed_${hour}" "$level" 120 "OT_ATMOSPHERE=hour=${hour}" | tail -1
  tags+=("${prefix}_fixed_${hour}")
done
.tools/venv/bin/python scripts/play/w2/shot.py --sheet "${prefix}_sheet" 3 "${tags[@]}"
