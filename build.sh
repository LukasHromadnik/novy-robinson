#!/bin/sh
# Translates the game code (needs python with capstone and pefile) and builds the native program.
set -e; cd "$(dirname "$0")"; SDL=${SDL:-$(ls -d /opt/homebrew/Cellar/sdl2/* | tail -1)}
PY=${PY:-python3}
[ -n "$SKIP_GEN" ] || "$PY" tools/recompile.py .. gen
mkdir -p build; F="-arch arm64 -O2 -g -fno-strict-aliasing -fwrapv -ffp-contract=off -Wno-everything -I$SDL/include/SDL2 -D_THREAD_SAFE"
for f in gen/*.c src/*.c src/*.m; do o=build/$(basename "${f%.*}").o; h=0; for x in src/*.h gen/*.h; do [ "$x" -nt "$o" ] && h=1; done; case $f in gen/*) h=0; [ src/cpu.h -nt "$o" ] && h=1;; esac; if [ "$f" -nt "$o" ] || [ $h = 1 ]; then echo "$F -c '$f' -o $o"; fi; done | xargs -P 10 -L 1 clang
clang -arch arm64 build/*.o -o build/robinson -L$SDL/lib -lSDL2 -framework Cocoa -framework Metal -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework Foundation -lm; echo built
