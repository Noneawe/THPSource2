#!/usr/bin/env bash
# Retail under Wine, headless, into each level (no input, SECONDS each); keeps the game's own log, THPCERR.LOG, which has its prints with the
# numbers filled in, as build/retail_log/levelN.LOG. usage: level_log.sh SECONDS LEVEL...   (levels: 0 Hangar .. 12 Warehouse, docs: atmosphere.cpp's table)
cd "$HOME/THPSource2" || exit 1
out=build/retail_log
mkdir -p "$out"
log=build/disc/files/SETUP/data/THPCERR.LOG
secs=$1; shift
[ -f "$log" ] && cp "$log" "$out/before.LOG"
for level in "$@"; do
    rm -f "$log"
    timeout "$secs" .tools/venv/bin/python scripts/play/retail/play_level.py "$level" > "$out/play_$level.txt" 2>&1
    bash scripts/play/p46/kill.sh > /dev/null 2>&1
    sleep 2
    if [ -f "$log" ]; then cp "$log" "$out/level$level.LOG"; else echo "level $level: no log (see $out/play_$level.txt)"; fi
done
[ -f "$out/before.LOG" ] && cp "$out/before.LOG" "$log"
echo done
