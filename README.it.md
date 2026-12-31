<p align="center">
  <img src="assets/logo.jpeg" alt="Make Wii Great Again" width="420">
</p>

<h1 align="center">Make Wii Great Again</h1>

<p align="center">
  <a href="https://github.com/ValerioMassimoDeCecco/make-wii-great-again/releases/latest"><img src="https://img.shields.io/badge/Windows-x64-0078D6?style=for-the-badge&logo=windows&logoColor=white" alt="Windows x64"></a>
  <a href="https://github.com/ValerioMassimoDeCecco/make-wii-great-again/releases/latest"><img src="https://img.shields.io/badge/Linux-x64-FCC624?style=for-the-badge&logo=linux&logoColor=black" alt="Linux x64"></a>
  <a href="https://fluxer.gg/sdpwEuee"><img src="https://img.shields.io/badge/Community-Fluxer-5865F2?style=for-the-badge" alt="Community Fluxer"></a>
</p>

<p align="center">
  <strong>Italiano</strong> | <a href="README.md">English</a>
</p>

## Indice

- [Cos'è e destinatari](#cosè-e-destinatari)
- [Funzionalità e uso](#funzionalità-e-uso)
- [Stack e architettura](#stack-e-architettura)
  - [Limiti noti e compatibilità](#limiti-noti-e-compatibilità)
- [Struttura del repository](#struttura-del-repository)
- [Prerequisiti](#prerequisiti)
- [Installazione](#installazione)
  - [Windows](#windows)
  - [Linux](#linux)
  - [Dal sorgente](#dal-sorgente)
- [Configurazione](#configurazione)
  - [config.ini](#configini)
  - [Variabili d'ambiente](#variabili-dambiente)
- [Database, migrazioni e servizi esterni](#database-migrazioni-e-servizi-esterni)
- [Sviluppo, build e deploy](#sviluppo-build-e-deploy)
  - [Opzioni CMake](#opzioni-cmake)
  - [Target di build](#target-di-build)
  - [Build manuale di un gioco](#build-manuale-di-un-gioco)
  - [Pacchetti e release](#pacchetti-e-release)
  - [CI](#ci)
- [Comandi e uso](#comandi-e-uso)
  - [CLI make-wii-great-again](#cli-make-wii-great-again)
  - [Make Wii Great Again Studio](#make-wii-great-again-studio)
  - [Eseguibile del gioco](#eseguibile-del-gioco)
  - [Input](#input)
- [Test e linting](#test-e-linting)
- [Problemi comuni](#problemi-comuni)
- [Contribuzione e licenza](#contribuzione-e-licenza)

## Cos'è e destinatari

Make Wii Great Again è un ricompilatore statico *ahead-of-time* (AOT) e un runtime nativo per giochi
Nintendo Wii (CPU PowerPC 750CL "Broadway"). Il codice macchina del gioco viene tradotto in C++,
compilato con la toolchain di sistema in un eseguibile nativo (Windows o Linux) ed eseguito
ricreando in software (HLE) i sottosistemi della console: grafica GX, audio AX, IOS/Starlet,
input, memoria e salvataggi su filesystem host.

- Non è un emulatore generico: non esiste traduzione dinamica (JIT). Le funzioni ricompilate
  girano in codice nativo; un interprete integrato copre i salti indiretti non registrati nella
  dispatch table AOT.
- È destinato a sviluppatori e utenti tecnici che vogliono ricompilare giochi Wii su Windows
  x64 o Linux x86-64, e a chi vuole contribuire al progetto.
- La compatibilità è sperimentale e limitata (vedi [Limiti noti e compatibilità](#limiti-noti-e-compatibilità)).
- Make Wii Great Again Studio è la GUI che automatizza selezione del file, ricompilazione e compilazione;
  i pacchetti di Studio **non includono** CMake né un compilatore C++, necessari per compilare i
  giochi.

## Funzionalità e uso

- **Ricompilazione statica AOT** — input `.dol`, `.wbfs`, `.iso`, `.rvz` oppure unità ottiche
  (Windows `X:` o `\\.\X:`, Linux `/dev/sr0..7`, `/dev/cdrom`, `/dev/dvd`). Da WBFS/ISO/RVZ viene
  decrittata la partizione DATA (AES-128-CBC); la partizione update non viene montata. RVZ è
  supportato solo con compressione `None`. Uso:
  `make-wii-great-again <file> [output.cpp] [--symbols <map>] [--split N|auto]` (dettagli in
  [CLI make-wii-great-again](#cli-make-wii-great-again)) oppure `Ricompila in EXE` / `Ricompila nativo Linux` in Studio.
- **Make Wii Great Again Studio** — GUI Windows (Win32) e Linux (Qt 6): selezione file, drag&drop, avvio con
  un percorso come primo argomento, rilevamento disco ottico, log filtrabile e costruzione
  dell'eseguibile nativo nel workspace. Vedi [Make Wii Great Again Studio](#make-wii-great-again-studio).
- **Runtime nativo** — Windows: finestra Win32, presenter D3D12, backend GX D3D12 predefinito con
  fallback CPU, audio XAudio2, input XInput/DualSense HID. Linux: video/audio/input SDL2 e
  rasterizzatore GX CPU. Vedi [Eseguibile del gioco](#eseguibile-del-gioco).
- **Input** — tastiera, mouse, controller e script deterministico `WII_INPUT_SCRIPT`; mapping
  completo in [Input](#input).
- **Configurazione** — `config.ini` e variabili d'ambiente; dettagli in
  [Configurazione](#configurazione).
- **Diagnostica** — `native_runtime.log`, screenshot BMP, dump del frame presentato/XFB, dump
  degli shader GX D3D12, uscita automatica dopo N frame o N millisecondi; tabella in
  [Variabili d'ambiente](#variabili-dambiente).
- **Aggiornamenti** — `Controlla aggiornamenti` interroga GitHub Releases: su Windows scarica e
  avvia l'installer verificando dimensione e SHA-256; su Linux propone di aprire la pagina della
  release. Vedi [Database, migrazioni e servizi esterni](#database-migrazioni-e-servizi-esterni).
- **Build e distribuzione** — CMake, CI GitHub Actions, installer Windows Inno Setup e AppImage
  Linux; dettagli in [Sviluppo, build e deploy](#sviluppo-build-e-deploy).

## Stack e architettura

| Ambito | Tecnologie |
| :--- | :--- |
| Linguaggio e build | C++20, CMake ≥ 3.20 |
| Ricompilatore (`make-wii-great-again`) | Lifter PowerPC 750CL → C++ (`include/ppc_lifter.hpp`), lettori DOL/WBFS/ISO/RVZ, import simboli |
| Runtime | Header-only `include/wii_runtime.hpp` + `src/runtime/native_main.cpp` (Windows) / `native_main_linux.cpp` (Linux) |
| Grafica Windows | Win32, Direct3D 12 (`gx_d3d12_*.hpp`, `native_renderer_d3d12.hpp`); fallback software (`gx_fifo.hpp`) |
| Grafica Linux | SDL2 (`native_renderer_sdl.hpp`) + rasterizzatore GX CPU (`gx_fifo.hpp`); nessun backend Vulkan implementato |
| Audio | HLE dei comandi AX (`audio_xaudio2.hpp` / `audio_sdl.hpp`), uscita 48 kHz |
| Input | `input_manager.hpp` (Windows: XInput 0–3, DualSense HID, tastiera/mouse), `input_sdl.hpp` (Linux: SDL2 GameController 0–3, tastiera/mouse) |
| Sistema, dischi e asset | IOS/Starlet HLE (`ios_ipc.hpp`), AES-128-CBC (bcrypt su Windows, OpenSSL su Linux), NAND su host, loader REL/RSO, parser U8/TPL/BRRES/BRLYT |
| GUI | Win32 nativo (`src/gui/main_gui.cpp`), Qt 6 Widgets/Network (`src/gui/main_gui_qt.cpp`) |
| Distribuzione | Inno Setup 6 (Windows), AppImage tipo 2 + `install.sh` (Linux) |

### Flusso di esecuzione

1. **Ricompilazione** — `make-wii-great-again` carica il DOL o l'immagine disco, individua il DOL principale e
   traduce le funzioni PowerPC in C++. Ogni file generato inizia con un marcatore:
   `Make Wii Great Again AOT Recompiler (file principale)`, `(file parte)` oppure
   `(header condiviso)`. `CMakeLists.txt` cerca i `.cpp` con questi marcatori nella propria
   directory e crea il target `Game_Native`; il nome dell'eseguibile è lo stem del file
   principale.
2. **Avvio** — `StartRecompiledGame` (emesso nel codice generato) carica il gioco, inizializza la
   dispatch table AOT e avvia il runtime. Le funzioni ricompilate girano in nativo; i salti
   indiretti verso indirizzi non registrati passano all'interprete di fallback.
3. **Memoria** — MEM1 in un buffer host da 128 MB (24 MB fisici), MEM2 da 64 MB; accessi guest
   big-endian con byteswap; MMIO su `0xCC`/`0xCD`.
4. **HLE**:
   - GX: FIFO comandi → CP/XF/lighting → rasterizzazione/TEV/EFB su D3D12 (Windows, se
     disponibile) o su rasterizzatore CPU; il presenter converte l'XFB YUYV in RGBA.
   - Audio: comandi AX interpretati in HLE e inviati a XAudio2 (Windows) o SDL2 (Linux) a 48 kHz.
   - IOS/Starlet: IPC in `ios_ipc.hpp`; salvataggi e dati nella cartella host `nand/`.
   - Input: tastiera/mouse/controller → stato Wiimote esteso (nunchuk/classic/none) e GameCube
     PAD virtuali (registri SI, slot 0–3).

```mermaid
flowchart TD
    IN["Input: DOL / WBFS / ISO / RVZ / disco"] --> CLI["make-wii-great-again (CLI AOT)"]
    WS["Make Wii Great Again Studio (Win32 / Qt 6)"] --> CLI
    CLI --> GEN["Sorgenti C++ generati<br/>stem.cpp / stem_N.cpp / stem_shared.hpp"]
    GEN --> BUILD["CMake target Game_Native"]
    WS --> BUILD
    BUILD --> EXE["Eseguibile nativo<br/>stem.exe / stem"]
    EXE --> RT["Runtime nativo (wii_runtime.hpp)"]
    RT --> AOT["Dispatch table AOT"]
    RT --> INT["Interprete fallback"]
    AOT --> HLE["HLE sottosistemi Wii"]
    INT --> HLE
    HLE --> GX["GX: FIFO, CP/XF, TEV, EFB"]
    GX --> D3D["D3D12 (Windows)"]
    GX --> CPU["Rasterizzatore CPU + SDL2 (Linux)"]
    HLE --> AUD["Audio AX HLE → XAudio2 / SDL2"]
    HLE --> IOS["IOS/Starlet HLE + NAND su host"]
    HLE --> INP["Input: tastiera, mouse, controller"]
    HLE --> MEM["MEM1 128 MB + MEM2 64 MB"]
```

### Limiti noti e compatibilità

Il titolo di riferimento dello sviluppo è Need for Speed: Undercover (Europe) (Es, It) in formato
RVZ. La compatibilità resta sperimentale: non esiste una percentuale ufficiale e la parità
visiva non è misurata. `docs/COMPATIBILITY.md` raccoglie lo stato dichiarato dei titoli e i dati
richiesti per una segnalazione.

Limiti tecnici dichiarati:

- parità visiva non raggiunta né misurata; filtro anisotropico non implementato; selezione mip
  assente; `TCG scale` non decodificato; `indUtcLod` non applicato; quantizzazione EFB solo con
  dither;
- audio AX verificato solo su test sintetici; eccezioni FPU/alignment parziali; cache/locked
  cache mancante;
- NAND grezza e partizione update non supportate (i salvataggi usano la cartella host `nand/`);
- REL/RSO reali non esercitati; USB reali non collegati;
- nessun backend Vulkan su Linux: `docs/linux-vulkan-aurora-plan.md` è solo un piano.

Per segnalare un titolo, `docs/COMPATIBILITY.md` richiede: DOL o nome del disco, log con
`[HOOKS]`, `[VI]`, `[PROF]`, `[CRASH]`, screenshot e riga `[PROF]` completa.

## Struttura del repository

```text
make-wii-great-again/
├─ src/
│  ├─ recompiler/          # CLI make-wii-great-again: main.cpp (codegen), cli_main.cpp
│  ├─ runtime/             # native_main.cpp (Windows), native_main_linux.cpp (Linux)
│  └─ gui/                 # Studio Windows (main_gui.cpp), Studio Linux Qt (main_gui_qt.cpp), versione e log
├─ include/                # lifter, runtime header-only, GX D3D12/CPU, input, IOS, formati disco/asset
├─ tests/                  # test C++ registrati con CTest
├─ tools/                  # script Python diagnostici e generatori di DOL/REL di test
├─ installer/
│  ├─ MakeWiiGreatAgainStudio.iss  # installer Windows Inno Setup
│  ├─ studio.ico
│  └─ linux/               # install.sh, build-appimage.sh, AppRun, make-wii-great-again-studio.desktop
├─ assets/                 # logo.jpeg
├─ docs/                   # COMPATIBILITY.md, EXECUTION_MODEL.md, piani e specifiche
├─ .github/
│  ├─ workflows/           # windows-build.yml, tracking.yml
│  └─ release-notes/       # note di release (es. v0.5.0.md)
├─ CMakeLists.txt
├─ config.ini              # configurazione runtime
├─ anywii-tracking.json    # sorgente di TRACKING.md
├─ TRACKING.md             # stato lavori, rigenerato dalla CI
├─ LICENSE                 # GPL-3.0
├─ README.md               # documentazione (inglese)
└─ README.it.md            # documentazione (italiano)
```

I file prodotti localmente da Studio o dalla CLI (`build/`, `build-linux/`, `logs/`, `nand/`,
`game_path.txt`, `<stem>.cpp`/`.hpp` nella root) sono esclusi da Git tramite `.gitignore`.

## Prerequisiti

| Requisito | Dettagli |
| :--- | :--- |
| CMake | ≥ 3.20 |
| Compilatore | C++20. Windows: Visual Studio 2022 x64 (MSVC) oppure MinGW-w64; Linux: GCC o Clang |
| Windows x64 | SDK Windows con `d3d12`, `dxgi`, `d3dcompiler`, `xaudio2`, `xinput`, `bcrypt`, `winhttp`, `comctl32`, `comdlg32`, `dwmapi`, `shell32`, `hid`, `setupapi` (inclusi nel workload C++ di Visual Studio 2022). Versioni di Windows testate: `[DA VERIFICARE]` (usare Windows 10 o 11 x64). |
| Linux x86-64 | Debian/Ubuntu: `cmake g++ pkg-config qt6-base-dev libsdl2-dev libssl-dev` (`xvfb` solo per esecuzione headless/CI). CMake richiede OpenSSL, PkgConfig, SDL2 e Threads; Qt 6 Widgets/Network serve solo per costruire Studio. Versioni minime di Qt 6, SDL2 e GCC/Clang: `[DA VERIFICARE]` (nessun minimo fissato in CMake; la CI usa i pacchetti di `ubuntu-latest`). |
| Python 3 | Opzionale. Serve per generare i DOL/REL sintetici dei test `rel_loader` e `codegen_split`. |
| Inno Setup 6 | Solo per creare l'installer Windows (`ISCC.exe`); la CI usa la 6.7.1. |
| Strumenti per compilare i giochi | CMake ≥ 3.20 e compilatore C++20 nel `PATH`, più le dipendenze runtime (Windows: SDK MSVC/MinGW; Linux: OpenSSL, pkg-config, SDL2, Threads). Non sono inclusi nei pacchetti Make Wii Great Again Studio. |
| GPU | Windows: Direct3D 12 Feature Level 11_0 consigliata; in caso di indisponibilità il runtime ripiega su CPU/WARP. Linux: nessuna GPU richiesta (rasterizzatore CPU). |

## Installazione

### Windows

1. Scarica `MakeWiiGreatAgain_Studio_Setup.exe` da
   [Releases](https://github.com/ValerioMassimoDeCecco/make-wii-great-again/releases/latest).
2. Esegui l'installer. È per-utente (`PrivilegesRequired=lowest`), x64, installa in
   `%LOCALAPPDATA%\Programs\Make Wii Great Again Studio`; lingue italiano/inglese; crea il collegamento nel
   menu Start (preselezionato) e sul desktop (opzionale). Rimuove eventuali `MakeWiiGreatAgainLauncher.exe`
   e il relativo collegamento delle versioni precedenti. La disinstallazione usa `unins000.exe`
   nella cartella di installazione.
3. Installazione silenziosa:
   ```powershell
   .\MakeWiiGreatAgain_Studio_Setup.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /DIR="C:\percorso\Make Wii Great Again Studio"
   ```
   L'updater usa `MakeWiiGreatAgain_Studio_Setup.exe /SILENT /NORESTART /RESTARTSTUDIO=1 /LOG`.
4. Per compilare giochi installa Visual Studio 2022 con workload C++ e CMake nel `PATH` (in
   alternativa MinGW-w64 + CMake/Ninja). I generatori provati da Studio sono, in ordine: Ninja,
   MinGW Makefiles, generatore predefinito.
5. Al primo avvio Studio estrae il runtime incorporato nel workspace
   `%LOCALAPPDATA%\Make Wii Great Again\versions\<versione>-<commit>`; se la cartella non è scrivibile usa
   `MakeWiiGreatAgain_Workspace` accanto all'eseguibile. Ogni versione/commit ha un workspace separato
   con file `.studio-ready`.
6. Avvia Studio, seleziona il gioco con `Sfoglia file` (o drag&drop), premi `Ricompila in EXE`,
   poi `Avvia gioco`.

### Linux

**Opzione A — AppImage dalla release**

```bash
chmod +x MakeWiiGreatAgain_Studio-x86_64.AppImage
./MakeWiiGreatAgain_Studio-x86_64.AppImage
```

Se FUSE non è disponibile (container, CI), estrai ed esegui con:

```bash
./MakeWiiGreatAgain_Studio-x86_64.AppImage --appimage-extract-and-run
```

Distribuzioni Linux testate: `[DA VERIFICARE]` (la CI usa `ubuntu-latest`).

**Opzione B — `install.sh` per-utente (dal repository)**

```bash
bash installer/linux/install.sh --appimage ./MakeWiiGreatAgain_Studio-x86_64.AppImage
# oppure da build locale:
bash installer/linux/install.sh --binary build-linux/Release/MakeWiiGreatAgain_Studio
```

- Prefisso predefinito: `${HOME:-/tmp}/.local`; opzioni: `--prefix DIR`, `--no-desktop`,
  `--uninstall [--prefix DIR]`.
- Copia in `$PREFIX/bin/MakeWiiGreatAgain_Studio`, crea `$PREFIX/share/applications/make-wii-great-again-studio.desktop`
  e le icone in `$PREFIX/share/icons/hicolor/...` (derivate da `assets/logo.jpeg`).
- Senza `--appimage`/`--binary` cerca `build/appimage/MakeWiiGreatAgain_Studio-x86_64.AppImage`, poi
  `build-linux/Release/MakeWiiGreatAgain_Studio`.

Per compilare giochi su Linux (non serve Qt 6; serve solo per costruire Studio):

```bash
sudo apt-get install cmake g++ pkg-config libsdl2-dev libssl-dev
```

Workspace di Studio Linux: `$XDG_DATA_HOME/Make Wii Great Again/versions/<versione>-<commit>`, altrimenti
`~/.local/share/Make Wii Great Again/versions/<versione>-<commit>`, con fallback `MakeWiiGreatAgain_Workspace`
accanto all'eseguibile.

### Dal sorgente

**Windows — MSVC (Visual Studio 2022 x64)**

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DWII_BUILD_TESTS=ON
cmake --build build --config Release --target MakeWiiGreatAgain_Studio
cmake --build build --config Release --target make-wii-great-again
cmake --build build --config Release --target MakeWiiGreatAgain_Tests
```

Output in `build/Release/`.

**Windows — MinGW-w64**

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DWII_BUILD_TESTS=ON
cmake --build build --parallel
```

Con MinGW `Game_Native` viene linkato con `-static -static-libgcc -static-libstdc++`; con generatori
non MSVC gli eseguibili vanno in `<build>/Release`.

**Linux**

```bash
sudo apt-get install cmake g++ pkg-config qt6-base-dev libsdl2-dev libssl-dev
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release -DWII_BUILD_TESTS=ON
cmake --build build-linux --parallel
ctest --test-dir build-linux --output-on-failure
```

Output in `build-linux/Release/`. Su Linux il `CMakeLists.txt` della root richiede Qt 6 anche per
configurare; per compilare solo i giochi senza Qt 6 usare il workspace generato da Studio, il cui
`CMakeLists.txt` richiede soltanto OpenSSL, PkgConfig, SDL2 e Threads.

## Configurazione

### config.ini

Il runtime cerca `config.ini` (passato come `config.ini` a `LoadFromFile`) in quest'ordine:
`config.ini`, `../config.ini`, `../../config.ini`; su Windows aggiunge il percorso storico
hardcoded `C:/Users/Valerio/Desktop/make-wii-great-again/config.ini`. Se non trova il file usa i default e
scrive `[CONFIG] Nessun config.ini trovato: uso i valori di default`.

Formato: righe `key=value`; righe vuote e commenti `#`/`;` ignorati; i booleani accettano `1` o
`true`; le chiavi sconosciute vengono ignorate.

| Chiave | Default | Valori / effetto |
| :--- | :--- | :--- |
| `width` | `1920` | Larghezza finestra |
| `height` | `1080` | Altezza finestra |
| `fullscreen` | `0` | `1`/`true` = schermo intero |
| `vsync` | `1` | `1`/`true` = VSync |
| `aspectRatio` | `0` | `0` = Auto dai registri VI; `-1` = ForceWide (16:9 deformato); `-2` = Stretch; `>0` = aspect assoluto |
| `deinterlace` | `weave` | `weave` o `bob`; override `WII_DEINTERLACE` |
| `gx_filter` | `hw` | `hw` segue i bit TexMode0; `fast`/`nearest`/`point`/`off` = point sampling livello 0 (maiuscole/spazi ignorati); override `WII_GX_FILTER`, poi `WII_TEX_FILTER` |
| `gx_backend` | `d3d12` | Solo Windows: `d3d12`/`dx12`/`hw`/`gpu`/`on`/`true`/`1` = D3D12, qualsiasi altro valore = CPU. Su Linux il backend è sempre CPU e la chiave non è usata. Override `WII_GX_BACKEND` |
| `targetFps` | `60` | FPS target del pacing |
| `masterVolume` | `1.0` | Volume master |
| `extension` | `nunchuk` | `none`, `nunchuk` o `classic` (minuscolo). Non è presente nel `config.ini` versionato, ma `SaveToFile` la scrive |

Note:

- `irSensitivity`, `stickDeadzone`, `nandDirectory`, `dataDirectory` esistono come campi con
  default nella struct di configurazione, ma il parser **non** li legge: eventuali righe con
  queste chiavi vengono ignorate.
- Il `config.ini` versionato imposta `gx_backend=d3d12`, che ha effetto solo su Windows.

### Variabili d'ambiente

Nessuna variabile è obbligatoria per giocare; la colonna *Obbligatoria* indica quando servono.
Valori di esempio fittizi.

**Runtime (Windows e Linux)**

| Nome | Scopo | Obbligatoria | Default | Esempio |
| :--- | :--- | :--- | :--- | :--- |
| `WII_GAME_PATH` | Percorso del gioco se non passato come primo argomento | No | vuoto (poi `<stem>.game_path.txt` / `game_path.txt` / `<stem>.dol` / `boot.dol`) | `C:\giochi\game.dol` |
| `WII_REL_MODULE` | Nome del modulo REL da caricare dal disco all'avvio (letto nel codice generato) | No | vuoto | `example.rel` |
| `WII_DEINTERLACE` | Modalità deinterlace: `weave` o `bob` | No | valore di `config.ini` (`weave`) | `bob` |
| `WII_GX_FILTER` / `WII_TEX_FILTER` | Filtro texture; `WII_GX_FILTER` ha precedenza. `fast`/`nearest`/`point`/`off` = point sampling livello 0, altro = `hw` | No | valore di `gx_filter` (`hw`) | `fast` |
| `WII_SSAA` | Supersampling interno GX, intero limitato a 1..2 | No | `1` | `2` |
| `WII_PRESENT_FILTER` | Filtro del presenter: `sharp`; `linear`/`bilinear`/`smooth`/`off` = lineare | No | `sharp` | `linear` |
| `WII_FIELDS` | `separate`/`fields`/`half`/`1` = presenta il solo campo corrente; altri valori = frame intero | No | frame intero | `separate` |
| `WII_DUMP_FRAME` | Frame XFB `N` (valori > 0) per il dump; con `WII_PRESENT_DUMP` salva una volta il primo frame presentato con seq ≥ N | No | nessuno | `600` |
| `WII_PRESENT_DUMP` | Path BMP del frame presentato; da solo salva periodicamente (throttle 500 ms) | No | nessuno | `frames\present.bmp` |
| `WII_XFB_DUMP` | Salva XFB YUYV grezzo + `.txt` con le dimensioni al frame `WII_DUMP_FRAME`; ignorato su Windows con D3D12 | No | nessuno | `xfb.bin` |
| `WII_QUIT_AFTER` | Esce dopo `N` frame XFB presentati | No | nessun limite | `600` |
| `WII_EXIT_MS` | Esce dopo `N` millisecondi dall'avvio | No | nessun limite | `15000` |
| `WII_SCREENSHOT_PATH` | Path BMP aggiuntivo: su Windows riscritto ogni 5 s e all'uscita; su Linux solo all'uscita | No | nessuno | `C:\temp\shot.bmp` |
| `WII_INPUT_SCRIPT` | File di maschere esadecimali per input deterministico (vedi [Input](#input)) | No | nessuno | `input_script.txt` |

**Solo Windows**

| Nome | Scopo | Obbligatoria | Default | Esempio |
| :--- | :--- | :--- | :--- | :--- |
| `WII_GX_BACKEND` | Backend GX: `d3d12`/`dx12`/`hw`/`gpu`/`on`/`true`/`1` = D3D12, altro = CPU; ha precedenza su `gx_backend` | No | `d3d12` (da `config.ini`) | `cpu` |
| `WII_RENDER_SCALE` | Scala di rendering D3D12 (double, limitata a 0.5–6.0) | No | `1.0` | `1.5` |
| `WII_SCREENSHOT_DIR` | Directory degli screenshot BMP periodici: `frame_%03llu.bmp` (D3D12) o `cpu_%03llu.bmp` (CPU) | No | nessuna | `C:\temp\shots` |
| `WII_GX_DUMP_SHADER_DIR` | Salva ogni nuovo PSO GX D3D12 in `<dir>\gx_pso_<N>.hlsl` prima di `D3DCompile` | No | nessuna | `C:\temp\shaders` |
| `UC_DX_SPEC_SYNC` | Se presente (qualsiasi valore), attiva la modalità diagnostica di sincronizzazione speculare del TEV D3D12 | No | non impostata | `1` |

**Build, Studio, installer e CI**

| Nome | Scopo | Obbligatoria | Default | Esempio |
| :--- | :--- | :--- | :--- | :--- |
| `WII_STUDIO_VERSION` | Versione letta da Inno Setup (`ISCC.exe`) | Sì, per creare l'installer Windows | nessuno | `0.5.0` |
| `WII_STUDIO_EXE` | Path di `MakeWiiGreatAgain_Studio.exe` per Inno Setup | Sì, per creare l'installer Windows | nessuno | `build\Release\MakeWiiGreatAgain_Studio.exe` |
| `WII_APPIMAGE_CACHE` | Cache per linuxdeploy, type2-runtime e appimagetool | No | `build/appimage-cache` | `/tmp/appimage-cache` |
| `QT_PLUGINS_DIR` | Directory plugin Qt 6 usata da `build-appimage.sh` per trovare `platforms/libqxcb.so` | No | ricerca via `qmake6` e `/usr/lib*/**/qt6/plugins` | `/usr/lib/x86_64-linux-gnu/qt6/plugins` |
| `GITHUB_SHA` | Commit incorporato nei binari se Git non è disponibile; verificato dalla CI | No | `git rev-parse HEAD`, altrimenti `unknown` | `4d7f4ba` |
| `GITHUB_REF_TYPE`, `GITHUB_REF_NAME` | Usate dalla CI per verificare che il tag sia `v<kStudioVersion>` | No | fornite da GitHub Actions | `tag`, `v0.5.0` |
| `GH_TOKEN`, `GH_REPO`, `TAG` | Usate dal job `release-assets` per creare/aggiornare la release e caricare gli asset | Sì nel job `release-assets` | fornite dal workflow | `v0.5.0` |
| `LOCALAPPDATA` | Base dell'installazione per-utente e del workspace Studio Windows | No | fornita da Windows | `C:\Users\utente\AppData\Local` |
| `USERPROFILE`, `PATH` | `USERPROFILE` aggiunge i percorsi Scoop di MinGW a `PATH`; `PATH` serve a trovare CMake e compilatore | No | fornite da Windows | `C:\Users\utente` |
| `XDG_DATA_HOME`, `HOME` | Base del workspace Studio Linux e del prefisso predefinito di `install.sh` (`$HOME/.local`) | No | `$HOME/.local/share`, `$HOME` | `/home/utente/.local/share` |

## Database, migrazioni e servizi esterni

- **Database e migrazioni**: nessuno. Il progetto non usa database, ORM, migrazioni, Docker né
  backend applicativi.
- **Dati locali**:
  - `config.ini` — configurazione runtime;
  - `<stem>.game_path.txt` - sidecar del percorso gioco per ogni eseguibile, scritto da Studio in
    root e `build/Release` e usato dal runtime (il legacy `game_path.txt` resta come fallback);
    ignorato da Git;
  - `nand/` — salvataggi e dati NAND mappati su cartella host nella working directory (non è
    un'immagine NAND raw);
  - `native_runtime.log` — log del runtime, troncato a ogni avvio nella working directory;
  - `native_screenshot.bmp` — screenshot finale (e periodico ogni 5 s su Windows);
  - `logs/compilazione-<timestamp>-<pid>.log` — log build di Studio Windows;
  - workspace di Studio — runtime estratto + `CMakeLists.txt` + `.studio-ready` (commit);
  - `TRACKING.md` — stato lavori generato da `anywii-tracking.json` con
    `python3 tools/tracking_to_md.py`.
- **Servizi esterni**:
  - **GitHub Releases API** `https://api.github.com/repos/ValerioMassimoDeCecco/make-wii-great-again/releases/latest`
    — usata dal pulsante `Controlla aggiornamenti` (richiede rete). Su Windows il controllo
    (WinHTTP, timeout 5 s per fase) confronta la versione con `kStudioVersion` ed esige l'asset
    `MakeWiiGreatAgain_Studio_Setup.exe` con `size` e `digest` SHA-256; se c'è una versione nuova il
    download parte subito, viene verificato (dimensione e SHA-256) e l'installer parte con
    `/SILENT /NORESTART /RESTARTSTUDIO=1 /LOG`. Su Linux (Qt Network, timeout 8000 ms) viene
    mostrata una richiesta per aprire la pagina della release, senza download automatico.
  - **GitHub download** — `installer/linux/build-appimage.sh` scarica linuxdeploy
    `1-alpha-20251107-1`, type2-runtime `20251108` e appimagetool `1.9.1`, verificati con SHA-256
    e salvati nella cache.
  - **GitHub Actions** — build, test e pubblicazione degli asset di release (vedi [CI](#ci)).
- Non sono presenti telemetria, analytics, account o credenziali applicative. I token usati in CI
  (`GH_TOKEN`) sono forniti da GitHub Actions: non inserire valori reali in file versionati.

## Sviluppo, build e deploy

### Opzioni CMake

| Opzione | Default | Effetto |
| :--- | :--- | :--- |
| `WII_BUILD_TESTS` | `ON` | Abilita `enable_testing()`, i target di test e `MakeWiiGreatAgain_Tests` |
| `WII_VERBOSE_BUILD_LOG` | `OFF` | Diagnostica verbosa: MSVC `/showIncludes` e `/VERBOSE`; GCC/Clang `-v -ftime-report` e linker `--verbose` |

`WII_BUILD_COMMIT` è calcolata da CMake (non è un'opzione utente): usa `git rev-parse HEAD` se Git
è disponibile, altrimenti `GITHUB_SHA`, altrimenti `unknown`. Il commit è incorporato in
`make-wii-great-again`, `MakeWiiGreatAgain_Studio` e `Game_Native` e la CI verifica che i binari di release
contengano `GITHUB_SHA`.

### Target di build

| Target | Tipo | Note |
| :--- | :--- | :--- |
| `make-wii-great-again` | Eseguibile | CLI AOT (`src/recompiler/main.cpp`, `cli_main.cpp`); collega `bcrypt` su Windows, `OpenSSL::Crypto` e `Threads::Threads` su Linux |
| `WiiNativeRuntime` | Libreria `INTERFACE` | Include `include/` e dipendenze runtime (`bcrypt` su Windows; crypto, SDL2, Threads su Linux) |
| `Game_Native` | Eseguibile | Creato solo se in root esiste un `.cpp` con marcatore `Make Wii Great Again AOT Recompiler (file principale)` o `(file parte)`; `OUTPUT_NAME` = stem del file principale; su Windows usa `native_main.cpp`, su Linux `native_main_linux.cpp` |
| `MakeWiiGreatAgain_Studio` | Eseguibile | GUI: Windows Win32 con updater WinHTTP e CRT statico MSVC; Linux Qt 6 Widgets/Network |
| `MakeWiiGreatAgain_Tests` | Target custom | Compila tutti i test di regressione e `rel_runtime_compile_check`; su Windows aggiunge i test D3D12 |
| `rel_runtime_compile_check` | Libreria `OBJECT` | Verifica di sola compilazione della compatibilità tra `rel_runtime.hpp` e `wii_runtime.hpp` |

Con generatori non MSVC gli output finiscono in `<build>/Release`.

### Build manuale di un gioco

Il `CMakeLists.txt` della root cerca i file generati nella root del repository: esegui `make-wii-great-again`
dalla root (o indica come output un percorso nella root) prima di compilare `Game_Native`.

```powershell
# Windows (build MSVC già configurata)
.\build\Release\make-wii-great-again.exe "C:\giochi\game.dol"
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target Game_Native
# eseguibile: build\Release\game.exe
```

```bash
# Linux (build già configurata)
./build-linux/Release/make-wii-great-again "/home/utente/giochi/game.dol"
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --parallel --target Game_Native
# eseguibile: build-linux/Release/game
```

La build manuale dalla root su Linux richiede Qt 6 in configure; in assenza di Qt 6, ricompila i
giochi dal workspace di Studio.

### Pacchetti e release

**Installer Windows (Inno Setup)**

```powershell
$version = "0.5.0"
$studio = (Resolve-Path build/Release/MakeWiiGreatAgain_Studio.exe).Path
New-Item -ItemType Directory -Force build/installer | Out-Null
$env:WII_STUDIO_VERSION = $version
$env:WII_STUDIO_EXE = $studio
& "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" "/O$((Resolve-Path build/installer).Path)" installer\MakeWiiGreatAgainStudio.iss
# output: build\installer\MakeWiiGreatAgain_Studio_Setup.exe
```

`installer/MakeWiiGreatAgainStudio.iss` richiede `WII_STUDIO_VERSION` e `WII_STUDIO_EXE`; `AppId` è
`MakeWiiGreatAgain.Studio`.

**AppImage Linux**

```bash
bash installer/linux/build-appimage.sh \
  build-linux/Release/MakeWiiGreatAgain_Studio \
  build/appimage/MakeWiiGreatAgain_Studio-x86_64.AppImage
```

Lo script richiede un ELF x86-64 e il plugin Qt 6 `platforms/libqxcb.so` (cerca
`QT_PLUGINS_DIR`, poi `qmake6 -query QT_INSTALL_PLUGINS`, poi `/usr/lib*/**/qt6/plugins`),
scarica gli strumenti fissati con SHA-256 e crea un AppImage tipo 2 con `AppRun` che esegue
`$HERE/usr/bin/MakeWiiGreatAgain_Studio "$@"`.

**Procedura di release**

1. Aggiorna `kStudioVersion` in `src/gui/studio_version.hpp` (attuale `0.5.3`).
2. Aggiungi facoltativamente `.github/release-notes/<tag>.md` (es. `.github/release-notes/v0.5.0.md`).
3. Crea il tag annotato `v<kStudioVersion>` sul commit e pusha commit e tag.
4. La CI rifiuta tag diversi da `v<kStudioVersion>`, verifica che i binari contengano il commit e
   pubblica la release.

### CI

`.github/workflows/windows-build.yml` scatta su push di tutti i branch e tag `v*`, su pull request
e su `workflow_dispatch`; espone i job:

| Job | Runner | Attività |
| :--- | :--- | :--- |
| `build` | `windows-latest` | Configura (test OFF, log verboso), compila `MakeWiiGreatAgain_Studio`, verifica tag/commit, crea l'installer con Inno Setup 6.7.1, esegue smoke test di doppia installazione e disinstallazione; artifact `Make-Wii-Great-Again-Studio-Setup-Windows` e `Make-Wii-Great-Again-Studio-Windows-Exe` |
| `appimage` | `ubuntu-latest` | Installa le dipendenze apt, configura `build-linux` con test ON, compila, esegue `ctest`, verifica che Studio sia un ELF contenente `GITHUB_SHA`, crea l'AppImage, smoke test con `xvfb-run ... --appimage-extract-and-run` e controllo di `.studio-ready`, test di `install.sh`; artifact `Make-Wii-Great-Again-Studio-AppImage` |
| `tests` | `windows-latest` | Configura `build-tests` con test ON, compila `MakeWiiGreatAgain_Tests` ed esegue `ctest -C Release` |
| `release-assets` | `windows-latest` | Solo per tag `v*`, dopo `build` e `appimage`: crea la release o aggiorna le note con `.github/release-notes/<tag>.md` (altrimenti `--generate-notes`) e carica con `--clobber` `MakeWiiGreatAgain_Studio_Setup.exe` e `MakeWiiGreatAgain_Studio-x86_64.AppImage` |

`.github/workflows/tracking.yml` su push in `main` rigenera `TRACKING.md` da
`anywii-tracking.json` con `python3 tools/tracking_to_md.py` e lo committa (`[skip ci]`); sulle
pull request verifica `git diff --exit-code -- TRACKING.md`.

## Comandi e uso

Make Wii Great Again non espone API di rete né librerie pubbliche: le interfacce sono la CLI `make-wii-great-again`, la
GUI Make Wii Great Again Studio, l'eseguibile di gioco generato e i target CMake.

### CLI make-wii-great-again

```text
make-wii-great-again <file.dol|file.wbfs|file.iso|file.rvz> [output.cpp] [--symbols <map_file>] [--split N|auto]
```

| Argomento | Descrizione |
| :--- | :--- |
| `<file>` | `.dol`, `.wbfs`, `.iso`, `.rvz`, oppure device ottico (Windows `X:` / `\\.\X:`, Linux `/dev/sr0..7`, `/dev/cdrom`, `/dev/dvd`) |
| `output.cpp` | Facoltativo; default `<stem(input)>.cpp` nella directory corrente. Lo stem preserva spazi, parentesi e virgole, sostituisce con `_` caratteri non validi, di controllo e `;`, rimuove punti/spazi finali e usa `game` se lo stem è vuoto o l'input è un device |
| `--symbols <map_file>` | Mappa simboli opzionale (CodeWarrior, Ghidra, Dolphin) |
| `--split N\|auto` (anche `--split=N\|auto`) | Numero di unità di traduzione; `auto` (default) calcola il minimo per non superare `1536 KiB` di C++ generato per TU. Se `N` è inferiore al minimo viene aumentato. Con split > 1 genera `<stem>.cpp`, `<stem>_1.cpp` … `<stem>_N-1.cpp` e `<stem>_shared.hpp` |

- Nessun argomento: stampa l'usage ed esce con codice 1.
- Input non caricabile: `Impossibile caricare il file DOL/WBFS/ISO/RVZ specificato.` ed exit code 1.
- RVZ: solo compressione `None`; altrimenti `[RVZ] Compressione non-None non supportata`.
- Prima di scrivere, la CLI rimuove dalla cartella di output i precedenti file generati
  riconosciuti dal marcatore o dal pattern `<stem>_N.cpp`/`<stem>_shared.hpp`.

```powershell
# Windows (MSVC)
.\build\Release\make-wii-great-again.exe "C:\giochi\game.dol"
.\build\Release\make-wii-great-again.exe "C:\giochi\game.rvz" game.cpp --split auto
.\build\Release\make-wii-great-again.exe "C:\giochi\game.iso" --symbols symbols.map --split 4
.\build\Release\make-wii-great-again.exe "\\.\D:"
```

```bash
# Linux
./build-linux/Release/make-wii-great-again "/home/utente/giochi/game.dol"
./build-linux/Release/make-wii-great-again "/home/utente/giochi/game.rvz" game.cpp --split 4
./build-linux/Release/make-wii-great-again /dev/sr0
```

### Make Wii Great Again Studio

**Avvio**

```powershell
# Windows (installazione per-utente predefinita)
& "$env:LOCALAPPDATA\Programs\Make Wii Great Again Studio\MakeWiiGreatAgain_Studio.exe"
# con un file preselezionato
& "$env:LOCALAPPDATA\Programs\Make Wii Great Again Studio\MakeWiiGreatAgain_Studio.exe" "C:\giochi\game.rvz"
```

```bash
# Linux (installazione in ~/.local)
~/.local/bin/MakeWiiGreatAgain_Studio
~/.local/bin/MakeWiiGreatAgain_Studio "/home/utente/giochi/game.rvz"
```

**Interfaccia**

- Windows: pulsanti `Sfoglia file`, `Ricompila in EXE`, `Avvia gioco`, `Controlla aggiornamenti`,
  `Annulla`; l'area output mostra solo la percentuale di completamento con barra proporzionale;
  etichette file `.wbfs · .iso · .rvz · .dol`. Il log completo di build è scritto in
  `logs/compilazione-<timestamp>-<pid>.log` e tenuto in memoria; `Copia log` (`Ctrl+C`),
  nello stile di Studio, compare solo dopo errori o build fallita.
- Linux (Qt 6): pulsanti `Sfoglia file`, `Ricompila nativo Linux`, `Avvia gioco`,
  `Controlla aggiornamenti`; l'area output mostra solo la percentuale di completamento con
  barra proporzionale; il log completo resta in memoria e `Copia log` compare solo dopo
  errori o build fallita.
- Entrambe accettano `.dol`, `.wbfs`, `.iso`, `.rvz`, device disco, drag&drop e un percorso come
  primo argomento della riga di comando.

**Pipeline di ricompilazione**

1. Esegue `make-wii-great-again` in-process con `--split=<numero core fisici>`.
2. Scrive `<stem>.game_path.txt` in root e in `build/Release`; per input `.dol` copia il file in
   `build/Release/<stem>.dol` (piu' l'alias legacy `boot.dol`), per le immagini disco lascia il
   percorso dell'immagine in `<stem>.game_path.txt`.
3. Configura CMake: se `build/CMakeCache.txt` manca configura con
   `-DCMAKE_BUILD_TYPE=Release -DWII_VERBOSE_BUILD_LOG=ON` (Windows prova in ordine i generatori
   Ninja, MinGW Makefiles e predefinito; Linux usa il generatore predefinito); se la cache
   esiste esegue comunque una riconfigurazione con `-DWII_VERBOSE_BUILD_LOG=ON` (su Windows con
   `--trace-expand`). Poi compila il target `Game_Native`.
4. L'eseguibile risultante è `build/Release/<stem>.exe` (Windows) o `build/Release/<stem>`
   (Linux). `Avvia gioco` lo lancia con working directory uguale alla cartella dell'eseguibile.

Senza checkout del repository, Studio estrae runtime incorporato e `CMakeLists.txt` nel workspace
descritto in [Installazione](#installazione).

### Eseguibile del gioco

```powershell
# Windows
.\build\Release\game.exe
.\build\Release\game.exe "C:\giochi\game.rvz"
```

```bash
# Linux
./build-linux/Release/game
./build-linux/Release/game "/home/utente/giochi/game.rvz"
```

**Ricerca del gioco**: `argv[1]`, poi `WII_GAME_PATH`; se vuoto `LoadDol` prova `gamePath`, il
sidecar per eseguibile `<stem>.game_path.txt` (cartella exe, poi directory corrente),
`<stem>.dol` (cartella exe, poi directory corrente), il legacy `game_path.txt`, `boot.dol`,
`./boot.dol`, `../boot.dol`, `../../boot.dol` e, solo su Windows, il percorso storico hardcoded
`C:/Users/Valerio/Desktop/make-wii-great-again/boot.dol`.

**Working directory**: `config.ini`, `game_path.txt`, `boot.dol`, `nand/`, `native_runtime.log` e
`native_screenshot.bmp` sono relativi alla directory corrente. Studio avvia il gioco dalla
cartella dell'eseguibile (`build/Release`).

**Controlli e uscita**

- `F9` = pulsante RESET (evento STM `/dev/stm/eventhook`); `F10` = chiusura del runtime.
- La chiusura della finestra invia l'evento POWER a STM; se il gioco non termina entro 2000 ms il
  runtime si chiude comunque.
- `WII_QUIT_AFTER` e `WII_EXIT_MS` forzano l'uscita dopo N frame o N millisecondi.
- `native_runtime.log` viene troncato a ogni avvio; `native_screenshot.bmp` è salvato ogni 5 s e
  all'uscita su Windows, solo all'uscita su Linux (se esiste un frame/XFB).
- Su Windows la finestra mostra LED e stato rumble del Wiimote nel titolo.

### Input

**Tastiera** (stesso mapping su Windows e Linux; su Linux richiede il focus della finestra):

| Azione Wii | Tasti |
| :--- | :--- |
| A | `Invio`, `Spazio`, `K` |
| B | `Backspace`, `RShift`, `L`, `B` |
| 1 / X | `Q`, `U`, `1` |
| 2 / Y | `E`, `I`, `2` |
| Plus | `P`, `M`, `F1` |
| Minus | `Tab` |
| Home | `Esc`, `H` |
| D-pad | Frecce |
| Stick nunchuk | `W`/`A`/`S`/`D` |
| Stick destro | Tastierino numerico `8`/`4`/`2`/`6` |
| C / L | `LShift` o `C` |
| Z / R | `Ctrl` o `Z` |
| ZL | `R` |
| ZR | `F` |
| Reset STM / chiusura | `F9` / `F10` |

**Mouse** (slot 0): sinistro = A, destro = B, centrale = Plus, X1 = Z, X2 = C. Il movimento
sposta il puntatore IR e genera gyro MotionPlus sintetico e shake; il click aggiorna anche lo
stato IR.

**Controller**

- Windows: XInput slot 0–3 (slot 0 = Wiimote + nunchuk; A/B/X/Y, LB/RB, trigger, Start/Back,
  D-pad, stick sinistro → nunchuk, stick destro → IR/gyro); DualSense via HID diretto con mapping
  equivalente; feedback rumble/LED tramite XInput o HID.
- Linux: SDL2 GameController 0–3 con mapping equivalente (A/B, X→1/X, Y→2/Y, Start/Back, LB/RB,
  trigger, stick sinistro → nunchuk, stick destro → IR/gyro); rumble via SDL.
- Il runtime espone anche i GameCube PAD virtuali (registri SI): slot 0 sempre connesso, slot
  1–3 connessi se il rispettivo controller è presente; i pulsanti derivano dallo stesso stato
  dello slot.

**Script di input deterministico (`WII_INPUT_SCRIPT`)**

Formato: una maschera esadecimale per riga; il frame `N` (0-based, una riga per frame) usa la
N-esima riga valida; righe vuote, righe che iniziano con `#` e righe non esadecimali vengono
ignorate. Mentre lo script è attivo, tastiera e mouse sono ignorati per lo slot 0; esaurite le
righe lo slot 0 resta neutro.

| Bit | Pulsante | Bit | Pulsante |
| :--- | :--- | :--- | :--- |
| 0 | A | 10 | D-pad destra |
| 1 | B | 11 | C |
| 2 | 1 | 12 | Z |
| 3 | 2 | 13 | ZL |
| 4 | Plus | 14 | ZR |
| 5 | Minus | 15 | X |
| 6 | Home | 16 | Y |
| 7 | D-pad su | 17 | L |
| 8 | D-pad giù | 18 | R |
| 9 | D-pad sinistra | | |

```text
# frame 0: neutro
00000000
# frame 1: A (bit 0)
00000001
# frame 2 e 3: A + Plus (bit 0 + bit 4)
00000011
00000011
```

Differenza di timing: su Linux lo script avanza a ogni `Poll`; su Windows è agganciato a `xfbSeq`
(una riga per frame XFB presentato).

## Test e linting

I test sono C++ e vengono registrati con CTest quando `WII_BUILD_TESTS=ON` (default).

```powershell
# Windows: configura, compila e esegue
cmake -S . -B build-tests -A x64 -DWII_BUILD_TESTS=ON
cmake --build build-tests --config Release --target MakeWiiGreatAgain_Tests
ctest --test-dir build-tests -C Release --output-on-failure
```

```bash
# Linux
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release -DWII_BUILD_TESTS=ON
cmake --build build-linux --parallel --target MakeWiiGreatAgain_Tests
ctest --test-dir build-linux --output-on-failure
# singolo test:
ctest --test-dir build-linux -R gx_runtime --output-on-failure
```

| Test CTest | Ambito | Piattaforma |
| :--- | :--- | :--- |
| `build_log` | Log e filtro del log di build | Tutte |
| `studio_version` | Parsing versione/tag/URL installer di Studio | Tutte |
| `wiimote_feedback` | Feedback Wiimote (rumble/LED) | Tutte |
| `asset_formats` | Parser asset U8/TPL/BRRES/BRLYT | Tutte |
| `system_ios` | IOS/Starlet HLE | Tutte |
| `input_script` | Parser dello script di input | Tutte |
| `audio_ax` | HLE audio AX | Tutte |
| `gx_visual` | GX: rasterizzazione e output visivo | Tutte |
| `gx_runtime` | GX: runtime e stato | Tutte |
| `libogc_resolver` | Risoluzione simboli libogc | Tutte |
| `ppc_compat` | Compatibilità lifter/FPU PowerPC | Tutte |
| `lifter_diagnostics` | Diagnostica del lifter | Tutte |
| `disc_reader` | Lettura immagini disco (WBFS/ISO/RVZ) | Tutte |
| `gx_d3d12`, `gx_d3d12_gpu`, `gx_d3d12_renderer` | Backend GX D3D12 (`gx_d3d12_renderer` salta con codice 77 se non disponibile) | Solo Windows |
| `rel_loader` | Loader REL con REL sintetico generato da Python | Solo con Python 3 |
| `codegen_split` | Codegen end-to-end (`--split 1`, `--split 2`, split automatico) | Solo con Python 3 |

- `rel_runtime_compile_check` è una libreria `OBJECT` di sola compilazione, non un test CTest.
- `tests/test_rvz.cpp` esiste ma **non** è registrato in `CMakeLists.txt` e usa un percorso
  hardcoded: non viene eseguito da CTest.
- Non sono configurati linter o formatter, né job di lint in CI. Per la diagnostica della build
  usare `-DWII_VERBOSE_BUILD_LOG=ON`; per lo stile, seguire il codice esistente.

## Problemi comuni

- **`Impossibile caricare il file DOL/WBFS/ISO/RVZ specificato.`** — file mancante, corrotto o
  formato non supportato. Per RVZ verificare che la compressione sia `None` (log
  `[RVZ] Compressione non-None non supportata`); WBFS/ISO/RVZ devono essere immagini disco Wii
  con partizione DATA (la partizione update non è montata); il DOL non deve essere un `.exe` o un
  DOL GameCube.
- **Studio non trova CMake o il compilatore** — installare CMake ≥ 3.20 e una toolchain C++20 nel
  `PATH`. Su Windows Studio cerca i generatori Ninja, MinGW Makefiles e quello predefinito e
  aggiunge al `PATH` `%USERPROFILE%\scoop\apps\mingw\current\bin` e
  `%USERPROFILE%\scoop\shims` se presenti. I pacchetti di Studio non includono CMake né
  compilatore.
- **Build del gioco fallita o `Game_Native` assente** — controllare il log (`logs/compilazione-*.log`
  su Windows, pannello log su Linux). `Game_Native` esiste solo se nella root del progetto c'è un
  `.cpp` con il marcatore in prima riga; rigenerare con Studio o `make-wii-great-again`. Il nome
  dell'eseguibile deriva dallo stem del file di input.
- **`config.ini` ignorato** — il runtime cerca solo `config.ini`, `../config.ini`,
  `../../config.ini` (più il percorso legacy hardcoded su Windows); controllare i log
  `[CONFIG] Provo path: ...` e `[CONFIG] File configurazione aperto: ...`. Le chiavi sconosciute
  e `irSensitivity`/`stickDeadzone`/`nandDirectory`/`dataDirectory` non vengono lette.
- **Aggiornamento Windows non disponibile** — servono rete verso `api.github.com` e `github.com`
  e una release con l'asset `MakeWiiGreatAgain_Studio_Setup.exe` che esponga `size` e `digest` SHA-256;
  se i metadati mancano o il download/la verifica falliscono Studio mostra un errore. Su Linux
  `Controlla aggiornamenti` apre solo la pagina della release.
- **Problemi grafici o dump su Windows** — se D3D12 non si inizializza, il runtime ripiega su
  CPU/WARP; per forzare il rasterizzatore software usare `gx_backend=cpu` o `WII_GX_BACKEND=cpu`.
  `WII_XFB_DUMP` viene ignorato con D3D12 (`[d3d12] WII_XFB_DUMP non disponibile con renderer
  D3D12: dump XFB grezzo ignorato`): usare il backend CPU o `WII_PRESENT_DUMP`. Su Linux il
  backend è sempre CPU: `gx_backend`/`WII_GX_BACKEND` non hanno effetto e non esiste backend
  Vulkan.
- **Screenshot o dump mancanti** — `WII_DUMP_FRAME` da solo non salva alcun BMP: serve
  `WII_PRESENT_DUMP`. `WII_PRESENT_DUMP` da solo salva periodicamente (throttle 500 ms).
  `WII_SCREENSHOT_PATH` su Linux è scritto solo all'uscita. I percorsi relativi sono risolti
  rispetto alla working directory; se non esiste un frame/XFB presentato lo screenshot viene
  saltato.
- **Input che non risponde** — con `WII_INPUT_SCRIPT` attivo tastiera e mouse sono ignorati per
  lo slot 0 e, a script esaurito, lo slot 0 resta neutro. Controllare che la finestra abbia il
  focus (tastiera su Linux) e che il controller sia sullo slot 0. Lo script avanza a ogni `Poll`
  su Linux e a ogni frame XFB su Windows.
- **Nunchuk/Classic non riconosciuto** — il `config.ini` versionato non contiene `extension`: il
  default è `nunchuk`. Impostare `extension=none` o `extension=classic` (minuscolo) nel
  `config.ini` della working directory.
- **`MakeWiiGreatAgain_Tests` fallisce se manca Python 3** — senza Python 3 in configure
  `test_codegen_split` non viene creato, ma `MakeWiiGreatAgain_Tests` lo elenca tra le dipendenze.
  Installare Python 3 e riconfigurare, oppure compilare i singoli target di test.
- **AppImage non parte** — se FUSE non è disponibile usare
  `--appimage-extract-and-run`; l'AppImage è x86-64 ed è costruito su `ubuntu-latest`.
- **Crash o blocco durante il gioco** — esaminare `native_runtime.log` nella working directory.
  Per una segnalazione servono i dati richiesti da `docs/COMPATIBILITY.md`: DOL o nome disco, log
  con `[HOOKS]`, `[VI]`, `[PROF]`, `[CRASH]`, screenshot e riga `[PROF]` completa.

## Contribuzione e licenza

- **Licenza**: GNU General Public License v3.0 (`LICENSE`). I contributi e i derivati sono
  distribuiti negli stessi termini.
- **Segnalazioni**: aprire una issue sul repository
  `https://github.com/ValerioMassimoDeCecco/make-wii-great-again`; per problemi di compatibilità allegare i
  dati elencati in [Limiti noti e compatibilità](#limiti-noti-e-compatibilità).
- **Modifiche al codice**:
  1. lavorare su un branch dedicato, una modifica per pull request;
  2. configurare con `WII_BUILD_TESTS=ON`, compilare ed eseguire `ctest` sulla piattaforma
     impattata;
  3. non committare file generati o di build (`build/`, `build-linux/`, `logs/`, `nand/`,
     `game_path.txt`, `<stem>.cpp`/`.hpp` nella root sono in `.gitignore`);
  4. se si modifica `anywii-tracking.json`, rigenerare `TRACKING.md` con
     `python3 tools/tracking_to_md.py` (la CI verifica che coincida);
  5. per modifiche che cambiano la release, aggiornare `kStudioVersion` in
     `src/gui/studio_version.hpp` e, se serve, `.github/release-notes/<tag>.md`;
  6. non esistono linter/formatter configurati: mantenere lo stile del codice circostante.
- **Riferimenti interni**: `docs/EXECUTION_MODEL.md` descrive il modello di esecuzione,
  `docs/COMPATIBILITY.md` lo stato di compatibilità, `TRACKING.md` l'avanzamento dei lavori.
  Alcune parti di `docs/` sono obsolete rispetto al codice: in caso di discrepanza vale il codice.

Repository: <https://github.com/ValerioMassimoDeCecco/make-wii-great-again> ·
Release: <https://github.com/ValerioMassimoDeCecco/make-wii-great-again/releases/latest>
