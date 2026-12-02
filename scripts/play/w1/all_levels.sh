#!/bin/bash
# Weather W1: the probe over every level, one after another (shared Wine prefix: never in parallel). Output build/w1/L<n>/
cd "$HOME/THPSource2" || exit 1
for n in ${@:-0 1 2 3 4 5 6 7 8 9 10 11 12}; do
  echo "== level $n"
  .tools/venv/bin/python scripts/play/w1/probe.py L$n $n 50 40,49 2>&1 | tail -2
done
echo ALLDONE
