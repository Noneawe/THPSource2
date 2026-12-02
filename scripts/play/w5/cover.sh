#!/bin/bash
# Weather W5: the cover map of every level as a picture. scripts/play/w5/cover.sh   -> build/w5/cover_L<level>.ppm and build/w5/cover_sheet.png
# (grey by the topmost surface's height, red where there is ground under a roof; the indoor levels are not mapped). 32-bit hooks build under Wine, llvmpipe.
cd "$HOME/THPSource2" || exit 1
mkdir -p build/w5
for level in 1 2 3 4 6 8 10; do
  .tools/venv/bin/python scripts/play/w2/shot.py "w5_cov$level" $level 20 "OT_ATMOSPHERE=hour=own,weather=rain" "OT_COVER_DUMP=Z:\\home\\austi\\THPSource2\\build\\w5\\cover" | tail -1 | cut -c1-40
  grep 'weather: cover' "build/w2/w5_cov$level/output.txt" | head -1
done
python3 scripts/play/w5/ppm2sheet.py build/w5/cover_sheet.png 1 2 3 4 6 8 10
