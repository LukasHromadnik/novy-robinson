<p align="center">
  <img src="docs/croc.png" alt="Robinson stojí u jezírka v pralese, na břehu leží krokodýl" width="100%">
</p>

<h1 align="center">Nový Robinson pro Mac</h1>

<p align="center">
  Dětská adventura z roku 1999 jako nativní aplikace pro Mac s Apple Silicon.<br>
  <b>Bez Windows, bez Wine, bez emulátoru.</b>
</p>

<p align="center">
  <a href="#co-je-navíc">Co je navíc</a> ·
  <a href="#instalace">Instalace</a> ·
  <a href="#jak-to-funguje">Jak to funguje</a> ·
  <a href="docs/VYVOJ.md">Pro vývojáře</a>
</p>

---

Robinson ztroskotal na ostrově. Postaví si dům, potká Pátka a hledá cestu domů. Hru **Nový Robinson** (*Новый Робинзон*) vytvořilo ruské studio Nikita a tenhle port spouští její českou verzi na dnešních Macích.

<img src="docs/wreck.png" alt="Robinson na pláži, v moři ztroskotaná loď" width="100%">

## Co je navíc

Hra samotná zůstala stejná. Kolem ní se změnilo tohle:

- **Ostré menu.** Stránky menu jsou čtyřikrát zvětšené neuronovou sítí.
- **Screenshoty u uložených her.** Místo malé miniatury je v menu obrázek celé scény.
- **Plynulý posun obrazu.** V originále závisel na rychlosti počítače, teď ho určuje čas a posuvník v menu.
- **Rychlejší start.** Logo a název jsou na jedné obrazovce, zatímco se hra načítá.
- **Uložené hry stranou.** Mají vlastní složku a původní data se nikdy nemění.

| Původní menu | Nové menu |
|:---:|:---:|
| <img src="docs/menu-puvodni.png" alt="Tlačítka menu v původním rozlišení"> | <img src="docs/menu-nove.jpg" alt="Stejná tlačítka ve čtyřnásobném rozlišení"> |

<p align="center">
  <img src="docs/load.jpg" alt="Obrazovka Nahrát hru, vybraná pozice s vrakem svítí" width="75%"><br>
  <sub>Nahrát hru: vybraná pozice svítí, ostatní jsou ztmavené.</sub>
</p>

## Instalace

> [!IMPORTANT]
> Potřebuješ vlastní kopii původní hry. Její program, scény, animace ani zvuky v repozitáři nejsou.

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

## Jak to funguje

```mermaid
flowchart LR
    A["Roby.exe a DLL<br>(x86, 1999)"] -->|recompile.py| B["Kód v C"]
    B --> D["Program<br>pro Apple Silicon"]
    C["Náhrada Windows<br>(SDL2, Metal)"] --> D
    E["Data z CD"] --> F["Nový Robinson.app"]
    D --> F
```

Původní strojový kód se jednou přeloží do C a zkompiluje pro procesory Apple. Služby Windows, které hra volá (okna, soubory, kreslení, zvuk), nahrazuje ručně psaná vrstva v `src/`. Za běhu se tedy nic neemuluje.

| Složka | Obsah |
|---|---|
| [`src/`](src) | náhrada Windows, zobrazení a nové menu |
| [`tools/`](tools) | překladač, jeho kontrola a příprava obrázků |
| [`menu/`](menu) | hotové stránky menu ve vysokém rozlišení |
| [`docs/`](docs) | [technické poznámky](docs/VYVOJ.md) a obrázky |

## Práva a poděkování

Neoficiální fanouškovský projekt, který není spojený s autory ani vydavateli hry. Práva ke hře a její grafice patří jejich držitelům, a to i u obrázků v `menu/` a `docs/`, které z ní vycházejí.

- **Hra:** Nikita, 1999
- **Zvětšení menu:** síť 4x-FSDedither-Riven z [OpenModelDB](https://openmodeldb.info) (GPL-3.0)
- **Knihovny:** [SDL](https://www.libsdl.org), [Capstone](https://www.capstone-engine.org), [pefile](https://github.com/erocarrera/pefile)
