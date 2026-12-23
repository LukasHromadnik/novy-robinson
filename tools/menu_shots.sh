#!/bin/sh
# Photographs every state of the menu (original size) for tools/enlarge.py: menu_shots.sh <output folder>
set -e; cd "$(dirname "$0")/.."; o=$1; mkdir -p "$o"
# a pressed button is only drawn pressed while the pointer is on it
run() { d=$(mktemp -d); ROBY_SAVE=$d ROBY_DATA=.. ROBY_TEST="$2" build/robinson >/dev/null 2>&1 || echo "run $1 failed"; }
P=""; t=5500; n=0; for y in 77 121 165 207 250; do n=$((n+1)); [ $n = 4 ] && continue; P="$P$t down 330 $y;$((t+300)) raw $o/press$n.bmp;$((t+400)) up 639 479;"; t=$((t+500)); done
# "save" (press4) works only from a running game
run main "5000 move 639 479;5300 raw $o/main.bmp;$P$t quit" &
run knobs "5000 move 200 5;5300 down 409 309;5500 move 300 309;5700 up 300 309;5800 down 429 369;6000 move 300 369;6200 up 300 369;6300 down 273 431;6500 move 400 431;6700 up 400 431;6800 move 639 479;7000 raw $o/knobs.bmp;7200 quit" &
run load "5000 click 330 165;5800 move 639 479;6100 raw $o/load.bmp;6200 down 160 453;6400 raw $o/loadpress1.bmp;6500 up 639 479;6600 down 480 453;6800 raw $o/loadpress2.bmp;6900 up 639 479;7000 quit" &
# a chosen empty place is lit
E=""; t=19500; for i in 5 6 7 8 9 10 11; do E="$E$t click $((80 + i % 4 * 160)) $((98 + i / 4 * 130));$((t + 200)) raw $o/lit$i.bmp;"; t=$((t + 300)); done
run save "5000 click 330 165;6000 click 80 100;6500 click 160 453;15000 click 598 455;17500 down 330 207;17800 raw $o/press4.bmp;17900 up 330 207;18300 move 639 479;18600 raw $o/save.bmp;18700 down 160 453;18900 raw $o/savepress1.bmp;19000 up 639 479;19100 down 480 453;19300 raw $o/savepress2.bmp;19400 up 639 479;$E$t quit" &
wait; ls "$o" | wc -l
