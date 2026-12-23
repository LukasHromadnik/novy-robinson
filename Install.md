# Instalace ze zdroje

> [!IMPORTANT]
> Potřebuješ vlastní kopii původní hry. Její program, scény, animace ani zvuky v repozitáři nejsou. Lze ji získat na webshare.

Potřeba je Mac s Apple Silicon, macOS 27, nástroje Xcode (`xcode-select --install`) a [Homebrew](https://brew.sh).

**1. Zkopíruj obsah CD do složky a repozitář naklonuj dovnitř jako `mac-port`:**

```
Nový Robinson/
├── Roby.exe, Ngi32.dll, MiniGame.dll, NAV32.DLL
├── *.MV, *.DAT …
├── DATA/
└── mac-port/      ← tento repozitář
```

**2. V `mac-port` připrav nástroje:**

```sh
brew install sdl2 sdl3
python3 -m venv build/venv
build/venv/bin/pip install capstone pefile
```

**3. Sestav a nainstaluj:**

```sh
PY=build/venv/bin/python ./build.sh && ./package.sh
```

Hotová hra je v `/Applications/Nový Robinson.app` a původní složku už ke hraní nepotřebuje. Uložené hry najdeš v `~/Library/Application Support/Novy Robinson/`.