#!/bin/bash
# shot.sh TSV|none PAGE OUT.png [W,H]: the 64-bit launcher (build/hooks/kits64) draws --page PAGE against that stats file, under Wine and Xvfb, saved as a PNG.
# A scratch install in build/s7/inst: the exe, SDL3.dll, Saves/stats.tsv, and Data/Game a link to the test install's ($OT_TEST_INSTALL) so the setup page is passed.
set -e
here=$(cd "$(dirname "$0")" && pwd)
cd ~/THPSource2
d=build/s7/inst
mkdir -p $d/Build $d/Saves $d/Data
[ -e $d/Data/Game ] || ln -sfn "${OT_TEST_INSTALL:-/mnt/c/VSCode/THPS2/opentony-test}/Data/Game" $d/Data/Game
[ -e $d/Data/Unpacked ] || ln -sfn "${OT_TEST_INSTALL:-/mnt/c/VSCode/THPS2/opentony-test}/Data/Unpacked" $d/Data/Unpacked   # the trick list (TRICKS.BIN) for the Tricks page
cp build/hooks/kits64/THPSource2.exe $d/
cp build/release/thpsource2-win64/Build/SDL3.dll $d/Build/
rm -f $d/Saves/stats.tsv $d/shot.bmp
[ "$1" != none ] && cp "$1" $d/Saves/stats.tsv
WINEDEBUG=-all timeout 60 xvfb-run -a -s "-screen 0 ${XVFB_SCREEN:-1600x1200x24}" wine $d/THPSource2.exe --size "${4:-1280,800}" --page "$2" \
    --screenshot "$(winepath -w $d/shot.bmp 2>/dev/null)" > build/s7/shot.log 2>&1 || true
.tools/venv/bin/python "$here/bmp2png.py" $d/shot.bmp "$3" && echo "saved $3"
