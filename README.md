# Nový Robinson, native Mac version

`tools/recompile.py` translates the x86 code of Roby.exe, Ngi32.dll, MiniGame.dll and NAV32.DLL to C (`gen/`).
It also embeds their data (variables, tables, resources) into the program, so the app needs no EXE or DLL; only a new translation does.
`src/` replaces the Windows services it calls (files, windows, GDI, DirectSound) using SDL2. No Wine, no emulator.

- Build: `PY=<python with capstone and pefile> ./build.sh && ./package.sh` (needs Homebrew sdl2 and sdl3)
- Check the translation against an x86 emulator: `python tools/verify.py .. /tmp/verify` (also needs unicorn)
- `package.sh` replaces `/Applications/Nový Robinson.app`; there is no other copy of the app
- Git holds the sources and `menu/` (pictures derived from the original game, which `build.sh` cannot make); `build.sh` makes `gen/` and `build/` again from the original game files in the parent folder
- Saves: `~/Library/Application Support/Novy Robinson/`. The game data inside the app is never modified.
- Scripted run: `ROBY_LOG=1 ROBY_TEST="8000 click 330 77;12000 shot a.bmp;13000 quit" build/robinson` with `ROBY_DATA=..`
- The picture is drawn with Metal on its own thread (`src/view.m`), so a delay in macOS window composition cannot stop the game
- The menu is shown in high resolution (`src/menu.m`). `menu/` holds its pages, enlarged once by the 4x-FSDedither-Riven network (openmodeldb.info, GPL-3.0). The game itself keeps its pixels
- The picture of a saved game in the menu is a screenshot of the scene (640x400 PNG) added to the end of its `N.ngb` when the game writes it. The original 128x96 picture stays at the start, and the game ignores the rest. The five games from the CD have theirs in `menu/shot0.png` to `shot4.png`
- Screenshots for older saves: `tools/save_shots.sh <saves folder> /tmp/scenes`, then `python tools/add_shot.py /tmp/scenes/5.bmp <saves folder>/DATA/5.ngb` (for the five from the CD: `/tmp/scenes/0.bmp menu/shot0.png`)
- Make `menu/` again: `tools/menu_shots.sh /tmp/shots`, then `python tools/enlarge.py /tmp/shots 4x-FSDedither-Riven.pth menu` (needs torch, spandrel, pillow)
- The original moved the view once per pass of its main loop, far too fast today. `PATCH` in `tools/recompile.py` ties it to time; the speed slider sets the speed (`scroll_step` in `src/user.c`)
- The original showed the publisher's logo and the title for 3 s each before it began to load. Now both are on one screen, which stays while the game loads, at least 1 s (`INTRO_MS` in `src/user.c`)
