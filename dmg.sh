#!/bin/sh
# Makes the installer build/novy-robinson.dmg from the app in /Applications. It contains data of the original game.
set -e; cd "$(dirname "$0")"; A="/Applications/Nový Robinson.app"; V=build/dmg/venv; O=build/novy-robinson.dmg
[ -d "$A" ] || { echo "run package.sh first"; exit 1; }
codesign --verify --deep --strict "$A"; mkdir -p build/dmg
[ -x $V/bin/dmgbuild ] || { python3 -m venv $V; $V/bin/pip install -q dmgbuild; }
swift tools/dmg_background.swift build/dmg/background.png 1; swift tools/dmg_background.swift build/dmg/background@2x.png 2
rm -f "$O"; $V/bin/dmgbuild -s tools/dmg_settings.py -D app="$A" "Nový Robinson" "$O"; hdiutil verify -quiet "$O"; echo "made $O"
