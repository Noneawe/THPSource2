#!/bin/bash
# Weather W1 step 5: build the cover tool and run it over the 13 levels; output build/w1/cover.txt
cd "$HOME/THPSource2" || exit 1
mkdir -p build/w1
g++ -std=c++20 -O2 -I src/assets scripts/play/w1/cover.cpp build/native/libopentony_assets.a -o build/w1/cover 2>&1 | head -30 || exit 1
D=build/assets/all-pkr/files/data
: > build/w1/cover.txt
for pair in 0:SKHAN 1:SKSL2 2:SKMAR 3:SKNY 4:SKVEN 5:SKSS 6:SKPH 7:SKBUL 8:SKB1 9:SKHVN 10:SKJAM 11:SKVANS 12:SKWARE; do
  n=${pair%%:*}; f=${pair##*:}
  printf "L%s " "$n" >> build/w1/cover.txt
  build/w1/cover $D/$f.PSX ${SPACING:-100} >> build/w1/cover.txt 2>&1
done
cat build/w1/cover.txt
