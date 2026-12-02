#!/bin/bash
# W10: every level's Default and four stops (scripts/play/w2/hours.sh) one after another: scripts/play/w10/all_hours.sh PREFIX [FRAME] [LEVELS...]
#   -> build/w2/<PREFIX>_L<n>_sheet.png and build/w2/<PREFIX>_L<n>_<stop>/frame.bgrx; build/w2/<PREFIX>.done when finished
cd "$HOME/THPSource2" || exit 1
prefix=$1; frame=${2:-60}; shift 2 2>/dev/null
levels=("$@"); [ ${#levels[@]} -eq 0 ] && levels=(0 1 2 3 4 5 6 7 8 9 10 11 12)
rm -f "build/w2/${prefix}.done"
for level in "${levels[@]}"; do
  bash scripts/play/w2/hours.sh "$level" "${prefix}_L${level}" "$frame" 2>&1 | tail -2
done
touch "build/w2/${prefix}.done"
