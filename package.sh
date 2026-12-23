#!/bin/sh
# Builds "Nový Robinson.app" and installs it in /Applications (the only copy), with its own copy of the game data.
set -e; cd "$(dirname "$0")"; G=..; A="/Applications/Nový Robinson.app"; T=build/app.tmp
if pgrep -f "^$A/Contents/MacOS/robinson" >/dev/null; then echo "quit the game first"; exit 1; fi
rm -rf "$T"; mkdir -p "$T/Contents/MacOS" "$T/Contents/Frameworks" "$T/Contents/Resources/game"
cp build/robinson "$T/Contents/MacOS/robinson"; L=$(otool -L build/robinson | awk '/libSDL2/{print $1}'); cp -L "$L" "$T/Contents/Frameworks/libSDL2.dylib"; chmod u+w "$T/Contents/Frameworks/libSDL2.dylib"
install_name_tool -id @rpath/libSDL2.dylib "$T/Contents/Frameworks/libSDL2.dylib" 2>/dev/null
install_name_tool -change "$L" @executable_path/../Frameworks/libSDL2.dylib "$T/Contents/MacOS/robinson" 2>/dev/null
# Homebrew's SDL2 is a layer over SDL3 and loads it from its own folder
cp -L /opt/homebrew/opt/sdl3/lib/libSDL3.0.dylib "$T/Contents/Frameworks/libSDL3.dylib"; chmod u+w "$T/Contents/Frameworks/libSDL3.dylib"; install_name_tool -id @rpath/libSDL3.dylib "$T/Contents/Frameworks/libSDL3.dylib" 2>/dev/null
R="$T/Contents/Resources/game"; for f in minigame.wdt MINIGAME.SDT baloon.dat CHESS.DAT crypt.dat DEMO.DAT HOUSE.DAT LOGO.DAT MAP.DAT PIPE.DAT; do cp -c "$G/$f" "$R/"; done
cp -c "$G"/*.MV "$R/"; cp -cR "$G/DATA" "$R/DATA"
[ -f menu/pages.bin ] || { echo "menu/ is missing, restore it with: git restore menu"; exit 1; }; cp -cR menu "$T/Contents/Resources/menu"
[ -f icon.icns ] && cp icon.icns "$T/Contents/Resources/"
cat > "$T/Contents/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>Nový Robinson</string><key>CFBundleDisplayName</key><string>Nový Robinson</string>
<key>CFBundleIdentifier</key><string>local.novy-robinson</string><key>CFBundleExecutable</key><string>robinson</string>
<key>CFBundleIconFile</key><string>icon</string><key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>1.0</string><key>CFBundleVersion</key><string>1</string>
<key>LSMinimumSystemVersion</key><string>27.0</string><key>LSApplicationCategoryType</key><string>public.app-category.adventure-games</string>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
P
xattr -cr "$T"; for l in "$T"/Contents/Frameworks/*.dylib; do codesign --force -s - "$l"; done; codesign --force -s - "$T"; codesign --verify --strict "$T"
rm -rf "$A"; mv "$T" "$A"; echo "made $A"
