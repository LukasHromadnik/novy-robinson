#!/bin/sh
# Loads saved games 0 to 9 from a copy of a saves folder and photographs their scenes: save_shots.sh <saves folder> <output folder>
cd "$(dirname "$0")/.."; o=$2; mkdir -p "$o"
one() { d=$(mktemp -d); cp -R "$1/" "$d/"; x=$((80 + $2 % 4 * 160)); y=$((98 + $2 / 4 * 130)); ROBY_SAVE=$d ROBY_DATA=.. ROBY_TEST="6000 click 330 165;7500 click $x $y;8200 click 160 453;16000 raw $o/$2.bmp;16300 quit" build/robinson >/dev/null 2>&1 || echo "$2 failed"; }
for g in "0 1 2 3 4" "5 6 7 8 9"; do for i in $g; do one "$1" $i & done; wait; done
