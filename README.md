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
  <strong>English</strong> | <a href="README.it.md">Italiano</a>
</p>

## Table of contents

- [What it is and who it is for](#what-it-is-and-who-it-is-for)
- [Features and usage](#features-and-usage)
- [Stack and architecture](#stack-and-architecture)
  - [Known limits and compatibility](#known-limits-and-compatibility)
- [Repository structure](#repository-structure)
- [Prerequisites](#prerequisites)
- [Installation](#installation)
  - [Windows](#windows)
  - [Linux](#linux)
  - [From source](#from-source)
- [Configuration](#configuration)
  - [config.ini](#configini)
  - [Environment variables](#environment-variables)
- [Database, migrations and external services](#database-migrations-and-external-services)
- [Development, build and deploy](#development-build-and-deploy)
  - [CMake options](#cmake-options)
  - [Build targets](#build-targets)
  - [Manual game build](#manual-game-build)
  - [Packages and releases](#packages-and-releases)
  - [CI](#ci)
- [Commands and usage](#commands-and-usage)
  - [make-wii-great-again CLI](#make-wii-great-again-cli)
  - [Make Wii Great Again Studio](#make-wii-great-again-studio)
  - [Game executable](#game-executable)
  - [Input](#input)
- [Tests and linting](#tests-and-linting)
- [Common issues](#common-issues)
- [Contributing and license](#contributing-and-license)

## What it is and who it is for

Make Wii Great Again is a static *ahead-of-time* (AOT) recompiler and native runtime for Nintendo Wii
games (PowerPC 750CL "Broadway" CPU). The game's machine code is translated into C++, compiled
with the system toolchain into a native executable (Windows or Linux) and executed by
reimplementing the console's subsystems in software (HLE): GX graphics, AX audio,
IOS/Starlet, input, memory and saves on the host filesystem.

- It is not a generic emulator: there is no dynamic translation (JIT). Recompiled functions
  run as native code; a built-in interpreter covers indirect jumps not registered in the AOT
  dispatch table.
- It is aimed at developers and technical users who want to recompile Wii games on Windows
  x64 or Linux x86-64, and at anyone who wants to contribute to the project.
- Compatibility is experimental and limited (see [Known limits and compatibility](#known-limits-and-compatibility)).
- Make Wii Great Again Studio is the GUI that automates file selection, recompilation and compilation;
  Studio packages **do not include** CMake or a C++ compiler, which are required to compile
  games.

## Features and usage

- **Static AOT recompilation** — input `.dol`, `.wbfs`, `.iso`, `.rvz` or optical drives
  (Windows `X:` or `\\.\X:`, Linux `/dev/sr0..7`, `/dev/cdrom`, `/dev/dvd`). WBFS/ISO/RVZ
  images have their DATA partition decrypted (AES-128-CBC); the update partition is not
  mounted. RVZ is supported only with `None` compression. Usage:
  `make-wii-great-again <file> [output.cpp] [--symbols <map>] [--split N|auto]` (details in
  [make-wii-great-again CLI](#make-wii-great-again-cli)) or `Ricompila in EXE` / `Ricompila nativo Linux` in Studio.
- **Make Wii Great Again Studio** — Windows (Win32) and Linux (Qt 6) GUI: file selection, drag & drop,
  launch with a path as first argument, optical drive detection, filterable log and native
  executable build in the workspace. See [Make Wii Great Again Studio](#make-wii-great-again-studio).
- **Native runtime** — Windows: Win32 window, D3D12 presenter, D3D12 GX backend by default with
  CPU fallback, XAudio2 audio, XInput/DualSense HID input. Linux: SDL2 video/audio/input and
  CPU GX rasterizer. See [Game executable](#game-executable).
- **Input** — keyboard, mouse, controllers and the deterministic `WII_INPUT_SCRIPT` script;
  full mapping in [Input](#input).
- **Configuration** — `config.ini` and environment variables; details in
  [Configuration](#configuration).
- **Diagnostics** — `native_runtime.log`, BMP screenshots, presented frame/XFB dumps, GX D3D12
  shader dumps, automatic exit after N frames or N milliseconds; table in
  [Environment variables](#environment-variables).
- **Updates** — `Controlla aggiornamenti` queries GitHub Releases: on Windows it downloads and
  runs the installer after verifying size and SHA-256; on Linux it offers to open the release
  page. See [Database, migrations and external services](#database-migrations-and-external-services).
- **Build and distribution** — CMake, GitHub Actions CI, Windows Inno Setup installer and Linux
  AppImage; details in [Development, build and deploy](#development-build-and-deploy).

## Stack and architecture

| Area | Technologies |
| :--- | :--- |
| Language and build | C++20, CMake ≥ 3.20 |
| Recompiler (`make-wii-great-again`) | PowerPC 750CL → C++ lifter (`include/ppc_lifter.hpp`), DOL/WBFS/ISO/RVZ readers, symbol import |
| Runtime | Header-only `include/wii_runtime.hpp` + `src/runtime/native_main.cpp` (Windows) / `native_main_linux.cpp` (Linux) |
| Windows graphics | Win32, Direct3D 12 (`gx_d3d12_*.hpp`, `native_renderer_d3d12.hpp`); software fallback (`gx_fifo.hpp`) |
| Linux graphics | SDL2 (`native_renderer_sdl.hpp`) + CPU GX rasterizer (`gx_fifo.hpp`); no Vulkan backend implemented |
| Audio | HLE of AX commands (`audio_xaudio2.hpp` / `audio_sdl.hpp`), 48 kHz output |
| Input | `input_manager.hpp` (Windows: XInput 0–3, DualSense HID, keyboard/mouse), `input_sdl.hpp` (Linux: SDL2 GameController 0–3, keyboard/mouse) |
| System, discs and assets | IOS/Starlet HLE (`ios_ipc.hpp`), AES-128-CBC (bcrypt on Windows, OpenSSL on Linux), host NAND, REL/RSO loaders, U8/TPL/BRRES/BRLYT parsers |
| GUI | Native Win32 (`src/gui/main_gui.cpp`), Qt 6 Widgets/Network (`src/gui/main_gui_qt.cpp`) |
| Distribution | Inno Setup 6 (Windows), type 2 AppImage + `install.sh` (Linux) |

### Execution flow

1. **Recompilation** — `make-wii-great-again` loads the DOL or disc image, locates the main DOL and
   translates the PowerPC functions into C++. Every generated file starts with a marker:
   `Make Wii Great Again AOT Recompiler (file principale)`, `(file parte)` or
   `(header condiviso)`. `CMakeLists.txt` looks for `.cpp` files with these markers in its own
   directory and creates the `Game_Native` target; the executable name is the stem of the main
   file.
2. **Startup** — `StartRecompiledGame` (emitted in the generated code) loads the game,
   initializes the AOT dispatch table and starts the runtime. Recompiled functions run as
   native code; indirect jumps to unregistered addresses go to the fallback interpreter.
3. **Memory** — MEM1 in a 128 MB host buffer (24 MB physical), MEM2 64 MB; big-endian guest
   accesses with byteswap; MMIO on `0xCC`/`0xCD`.
4. **HLE**:
   - GX: command FIFO → CP/XF/lighting → rasterization/TEV/EFB on D3D12 (Windows, if
     available) or on the CPU rasterizer; the presenter converts XFB YUYV to RGBA.
   - Audio: AX commands interpreted in HLE and sent to XAudio2 (Windows) or SDL2 (Linux) at
     48 kHz.
   - IOS/Starlet: IPC in `ios_ipc.hpp`; saves and data in the host `nand/` folder.
   - Input: keyboard/mouse/controller → extended Wiimote state (nunchuk/classic/none) and
     virtual GameCube PADs (SI registers, slots 0–3).

```mermaid
flowchart TD
    IN["Input: DOL / WBFS / ISO / RVZ / disc"] --> CLI["make-wii-great-again (AOT CLI)"]
    WS["Make Wii Great Again Studio (Win32 / Qt 6)"] --> CLI
    CLI --> GEN["Generated C++ sources<br/>stem.cpp / stem_N.cpp / stem_shared.hpp"]
    GEN --> BUILD["CMake target Game_Native"]
    WS --> BUILD
    BUILD --> EXE["Native executable<br/>stem.exe / stem"]
    EXE --> RT["Native runtime (wii_runtime.hpp)"]
    RT --> AOT["AOT dispatch table"]
    RT --> INT["Fallback interpreter"]
    AOT --> HLE["Wii subsystem HLE"]
    INT --> HLE
    HLE --> GX["GX: FIFO, CP/XF, TEV, EFB"]
    GX --> D3D["D3D12 (Windows)"]
    GX --> CPU["CPU rasterizer + SDL2 (Linux)"]
    HLE --> AUD["AX audio HLE → XAudio2 / SDL2"]
    HLE --> IOS["IOS/Starlet HLE + host NAND"]
    HLE --> INP["Input: keyboard, mouse, controllers"]
    HLE --> MEM["MEM1 128 MB + MEM2 64 MB"]
```

### Known limits and compatibility

The reference development title is Need for Speed: Undercover (Europe) (Es, It) in RVZ format.
Compatibility remains experimental: there is no official percentage and visual parity has not
been measured. `docs/COMPATIBILITY.md` collects the declared title status and the data required
for a report.

Declared technical limits:

- visual parity not achieved or measured; anisotropic filtering not implemented; mip selection
  missing; `TCG scale` not decoded; `indUtcLod` not applied; EFB quantization only with dither;
- AX audio verified only on synthetic tests; FPU/alignment exceptions partial; cache/locked
  cache missing;
- raw NAND and update partition not supported (saves use the host `nand/` folder);
- real REL/RSO modules not exercised; real USB devices not connected;
- no Vulkan backend on Linux: `docs/linux-vulkan-aurora-plan.md` is only a plan.

To report a title, `docs/COMPATIBILITY.md` requires: DOL or disc name, a log with `[HOOKS]`,
`[VI]`, `[PROF]`, `[CRASH]`, a screenshot and a full `[PROF]` line.

## Repository structure

```text
make-wii-great-again/
├─ src/
│  ├─ recompiler/          # make-wii-great-again CLI: main.cpp (codegen), cli_main.cpp
│  ├─ runtime/             # native_main.cpp (Windows), native_main_linux.cpp (Linux)
│  └─ gui/                 # Windows Studio (main_gui.cpp), Linux Qt Studio (main_gui_qt.cpp), version and log
├─ include/                # lifter, header-only runtime, GX D3D12/CPU, input, IOS, disc/asset formats
├─ tests/                  # C++ tests registered with CTest
├─ tools/                  # Python diagnostic scripts and test DOL/REL generators
├─ installer/
│  ├─ MakeWiiGreatAgainStudio.iss  # Windows Inno Setup installer
│  ├─ studio.ico
│  └─ linux/               # install.sh, build-appimage.sh, AppRun, make-wii-great-again-studio.desktop
├─ assets/                 # logo.jpeg
├─ docs/                   # COMPATIBILITY.md, EXECUTION_MODEL.md, plans and specs
├─ .github/
│  ├─ workflows/           # windows-build.yml, tracking.yml
│  └─ release-notes/       # release notes (e.g. v0.5.0.md)
├─ CMakeLists.txt
├─ config.ini              # runtime configuration
├─ anywii-tracking.json    # source of TRACKING.md
├─ TRACKING.md             # work status, regenerated by CI
├─ LICENSE                 # GPL-3.0
├─ README.md               # documentation (English)
└─ README.it.md            # documentation (Italian)
```

Files produced locally by Studio or the CLI (`build/`, `build-linux/`, `logs/`, `nand/`,
`game_path.txt`, `<stem>.cpp`/`.hpp` in the root) are excluded from Git via `.gitignore`.

## Prerequisites

| Requirement | Details |
| :--- | :--- |
| CMake | ≥ 3.20 |
| Compiler | C++20. Windows: Visual Studio 2022 x64 (MSVC) or MinGW-w64; Linux: GCC or Clang |
| Windows x64 | Windows SDK with `d3d12`, `dxgi`, `d3dcompiler`, `xaudio2`, `xinput`, `bcrypt`, `winhttp`, `comctl32`, `comdlg32`, `dwmapi`, `shell32`, `hid`, `setupapi` (included in the Visual Studio 2022 C++ workload). Tested Windows versions: `[DA VERIFICARE]` (use Windows 10 or 11 x64). |
| Linux x86-64 | Debian/Ubuntu: `cmake g++ pkg-config qt6-base-dev libsdl2-dev libssl-dev` (`xvfb` only for headless/CI runs). CMake requires OpenSSL, PkgConfig, SDL2 and Threads; Qt 6 Widgets/Network is only needed to build Studio. Minimum Qt 6, SDL2 and GCC/Clang versions: `[DA VERIFICARE]` (no minimum set in CMake; CI uses the `ubuntu-latest` packages). |
| Python 3 | Optional. Used to generate the synthetic DOL/REL files for the `rel_loader` and `codegen_split` tests. |
| Inno Setup 6 | Only to create the Windows installer (`ISCC.exe`); CI uses 6.7.1. |
| Game build tools | CMake ≥ 3.20 and a C++20 compiler in `PATH`, plus the runtime dependencies (Windows: MSVC/MinGW SDK; Linux: OpenSSL, pkg-config, SDL2, Threads). Not included in Make Wii Great Again Studio packages. |
| GPU | Windows: Direct3D 12 Feature Level 11_0 recommended; if unavailable the runtime falls back to CPU/WARP. Linux: no GPU required (CPU rasterizer). |

## Installation

### Windows

1. Download `MakeWiiGreatAgain_Studio_Setup.exe` from
   [Releases](https://github.com/ValerioMassimoDeCecco/make-wii-great-again/releases/latest).
2. Run the installer. It is per-user (`PrivilegesRequired=lowest`), x64, installs into
   `%LOCALAPPDATA%\Programs\Make Wii Great Again Studio`; Italian/English languages; creates the Start menu
   shortcut (pre-selected) and desktop shortcut (optional). It removes any previous
   `MakeWiiGreatAgainLauncher.exe` and its shortcut. Uninstall uses `unins000.exe` in the installation
   folder.
3. Silent install:
   ```powershell
   .\MakeWiiGreatAgain_Studio_Setup.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /DIR="C:\path\Make Wii Great Again Studio"
   ```
   The updater runs `MakeWiiGreatAgain_Studio_Setup.exe /SILENT /NORESTART /RESTARTSTUDIO=1 /LOG`.
4. To compile games, install Visual Studio 2022 with the C++ workload and CMake in `PATH`
   (alternatively MinGW-w64 + CMake/Ninja). The generators tried by Studio are, in order:
   Ninja, MinGW Makefiles, default generator.
5. On first launch Studio extracts the embedded runtime into the
   `%LOCALAPPDATA%\Make Wii Great Again\versions\<version>-<commit>` workspace; if that folder is not
   writable it uses `MakeWiiGreatAgain_Workspace` next to the executable. Each version/commit has a
   separate workspace with a `.studio-ready` file.
6. Start Studio, select the game with `Sfoglia file` (or drag & drop), press `Ricompila in EXE`,
   then `Avvia gioco`.

### Linux

**Option A — AppImage from the release**

```bash
chmod +x MakeWiiGreatAgain_Studio-x86_64.AppImage
./MakeWiiGreatAgain_Studio-x86_64.AppImage
```

If FUSE is unavailable (containers, CI), extract and run with:

```bash
./MakeWiiGreatAgain_Studio-x86_64.AppImage --appimage-extract-and-run
```

Tested Linux distributions: `[DA VERIFICARE]` (CI uses `ubuntu-latest`).

**Option B — per-user `install.sh` (from the repository)**

```bash
bash installer/linux/install.sh --appimage ./MakeWiiGreatAgain_Studio-x86_64.AppImage
# or from a local build:
bash installer/linux/install.sh --binary build-linux/Release/MakeWiiGreatAgain_Studio
```

- Default prefix: `${HOME:-/tmp}/.local`; options: `--prefix DIR`, `--no-desktop`,
  `--uninstall [--prefix DIR]`.
- Copies to `$PREFIX/bin/MakeWiiGreatAgain_Studio`, creates
  `$PREFIX/share/applications/make-wii-great-again-studio.desktop` and icons in
  `$PREFIX/share/icons/hicolor/...` (derived from `assets/logo.jpeg`).
- Without `--appimage`/`--binary` it looks for `build/appimage/MakeWiiGreatAgain_Studio-x86_64.AppImage`,
  then `build-linux/Release/MakeWiiGreatAgain_Studio`.

To compile games on Linux (Qt 6 is not needed; it is only needed to build Studio):

```bash
sudo apt-get install cmake g++ pkg-config libsdl2-dev libssl-dev
```

Linux Studio workspace: `$XDG_DATA_HOME/Make Wii Great Again/versions/<version>-<commit>`, otherwise
`~/.local/share/Make Wii Great Again/versions/<version>-<commit>`, with `MakeWiiGreatAgain_Workspace` as fallback
next to the executable.

### From source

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

With MinGW `Game_Native` is linked with `-static -static-libgcc -static-libstdc++`; with
non-MSVC generators executables go to `<build>/Release`.

**Linux**

```bash
sudo apt-get install cmake g++ pkg-config qt6-base-dev libsdl2-dev libssl-dev
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release -DWII_BUILD_TESTS=ON
cmake --build build-linux --parallel
ctest --test-dir build-linux --output-on-failure
```

Output in `build-linux/Release/`. On Linux the root `CMakeLists.txt` requires Qt 6 even to
configure; to build only games without Qt 6 use the workspace generated by Studio, whose
`CMakeLists.txt` only requires OpenSSL, PkgConfig, SDL2 and Threads.

## Configuration

### config.ini

The runtime looks for `config.ini` (passed as `config.ini` to `LoadFromFile`) in this order:
`config.ini`, `../config.ini`, `../../config.ini`; on Windows it also appends the hardcoded
legacy path `C:/Users/Valerio/Desktop/make-wii-great-again/config.ini`. If the file is not found it uses
the defaults and prints `[CONFIG] Nessun config.ini trovato: uso i valori di default`.

Format: `key=value` lines; empty lines and `#`/`;` comments are ignored; booleans accept `1` or
`true`; unknown keys are ignored.

| Key | Default | Values / effect |
| :--- | :--- | :--- |
| `width` | `1920` | Window width |
| `height` | `1080` | Window height |
| `fullscreen` | `0` | `1`/`true` = fullscreen |
| `vsync` | `1` | `1`/`true` = VSync |
| `aspectRatio` | `0` | `0` = Auto from VI registers; `-1` = ForceWide (stretched 16:9); `-2` = Stretch; `>0` = absolute aspect |
| `deinterlace` | `weave` | `weave` or `bob`; overridden by `WII_DEINTERLACE` |
| `gx_filter` | `hw` | `hw` follows TexMode0 bits; `fast`/`nearest`/`point`/`off` = level 0 point sampling (case/spaces ignored); overridden by `WII_GX_FILTER`, then `WII_TEX_FILTER` |
| `gx_backend` | `d3d12` | Windows only: `d3d12`/`dx12`/`hw`/`gpu`/`on`/`true`/`1` = D3D12, any other value = CPU. On Linux the backend is always CPU and the key is unused. Overridden by `WII_GX_BACKEND` |
| `targetFps` | `60` | Target pacing FPS |
| `masterVolume` | `1.0` | Master volume |
| `extension` | `nunchuk` | `none`, `nunchuk` or `classic` (lowercase). It is not present in the versioned `config.ini`, but `SaveToFile` writes it |

Notes:

- `irSensitivity`, `stickDeadzone`, `nandDirectory`, `dataDirectory` exist as fields with
  defaults in the configuration struct, but the parser does **not** read them: any lines with
  these keys are ignored.
- The versioned `config.ini` sets `gx_backend=d3d12`, which only takes effect on Windows.

### Environment variables

No variable is mandatory to play; the *Mandatory* column states when they are needed. Example
values are fictional.

**Runtime (Windows and Linux)**

| Name | Purpose | Mandatory | Default | Example |
| :--- | :--- | :--- | :--- | :--- |
| `WII_GAME_PATH` | Game path when not passed as first argument | No | empty (then `<stem>.game_path.txt` / `game_path.txt` / `<stem>.dol` / `boot.dol`) | `C:\games\game.dol` |
| `WII_REL_MODULE` | Name of the REL module to load from disc at startup (read in generated code) | No | empty | `example.rel` |
| `WII_DEINTERLACE` | Deinterlace mode: `weave` or `bob` | No | `config.ini` value (`weave`) | `bob` |
| `WII_GX_FILTER` / `WII_TEX_FILTER` | Texture filter; `WII_GX_FILTER` takes precedence. `fast`/`nearest`/`point`/`off` = level 0 point sampling, anything else = `hw` | No | `gx_filter` value (`hw`) | `fast` |
| `WII_SSAA` | Internal GX supersampling, integer clamped to 1..2 | No | `1` | `2` |
| `WII_PRESENT_FILTER` | Presenter filter: `sharp`; `linear`/`bilinear`/`smooth`/`off` = linear | No | `sharp` | `linear` |
| `WII_FIELDS` | `separate`/`fields`/`half`/`1` = present only the current field; any other value = full frame | No | full frame | `separate` |
| `WII_DUMP_FRAME` | XFB frame `N` (values > 0) for dumping; with `WII_PRESENT_DUMP` saves once the first presented frame with seq ≥ N | No | none | `600` |
| `WII_PRESENT_DUMP` | BMP path for the presented frame; on its own saves periodically (500 ms throttle) | No | none | `frames\present.bmp` |
| `WII_XFB_DUMP` | Saves raw YUYV XFB + `.txt` with dimensions at frame `WII_DUMP_FRAME`; ignored on Windows with D3D12 | No | none | `xfb.bin` |
| `WII_QUIT_AFTER` | Exits after `N` presented XFB frames | No | no limit | `600` |
| `WII_EXIT_MS` | Exits `N` milliseconds after startup | No | no limit | `15000` |
| `WII_SCREENSHOT_PATH` | Extra BMP path: on Windows rewritten every 5 s and on exit; on Linux only on exit | No | none | `C:\temp\shot.bmp` |
| `WII_INPUT_SCRIPT` | Hex mask file for deterministic input (see [Input](#input)) | No | none | `input_script.txt` |

**Windows only**

| Name | Purpose | Mandatory | Default | Example |
| :--- | :--- | :--- | :--- | :--- |
| `WII_GX_BACKEND` | GX backend: `d3d12`/`dx12`/`hw`/`gpu`/`on`/`true`/`1` = D3D12, anything else = CPU; takes precedence over `gx_backend` | No | `d3d12` (from `config.ini`) | `cpu` |
| `WII_RENDER_SCALE` | D3D12 render scale (double, clamped to 0.5–6.0) | No | `1.0` | `1.5` |
| `WII_SCREENSHOT_DIR` | Directory for periodic BMP screenshots: `frame_%03llu.bmp` (D3D12) or `cpu_%03llu.bmp` (CPU) | No | none | `C:\temp\shots` |
| `WII_GX_DUMP_SHADER_DIR` | Saves every new GX D3D12 PSO to `<dir>\gx_pso_<N>.hlsl` before `D3DCompile` | No | none | `C:\temp\shaders` |
| `UC_DX_SPEC_SYNC` | If present (any value), enables the diagnostic TEV D3D12 speculative sync mode | No | unset | `1` |

**Build, Studio, installer and CI**

| Name | Purpose | Mandatory | Default | Example |
| :--- | :--- | :--- | :--- | :--- |
| `WII_STUDIO_VERSION` | Version read by Inno Setup (`ISCC.exe`) | Yes, to create the Windows installer | none | `0.5.0` |
| `WII_STUDIO_EXE` | Path to `MakeWiiGreatAgain_Studio.exe` for Inno Setup | Yes, to create the Windows installer | none | `build\Release\MakeWiiGreatAgain_Studio.exe` |
| `WII_APPIMAGE_CACHE` | Cache for linuxdeploy, type2-runtime and appimagetool | No | `build/appimage-cache` | `/tmp/appimage-cache` |
| `QT_PLUGINS_DIR` | Qt 6 plugin directory used by `build-appimage.sh` to find `platforms/libqxcb.so` | No | search via `qmake6` and `/usr/lib*/**/qt6/plugins` | `/usr/lib/x86_64-linux-gnu/qt6/plugins` |
| `GITHUB_SHA` | Commit embedded in binaries when Git is unavailable; verified by CI | No | `git rev-parse HEAD`, otherwise `unknown` | `4d7f4ba` |
| `GITHUB_REF_TYPE`, `GITHUB_REF_NAME` | Used by CI to verify the tag is `v<kStudioVersion>` | No | provided by GitHub Actions | `tag`, `v0.5.0` |
| `GH_TOKEN`, `GH_REPO`, `TAG` | Used by the `release-assets` job to create/update the release and upload assets | Yes in the `release-assets` job | provided by the workflow | `v0.5.0` |
| `LOCALAPPDATA` | Base for per-user installation and the Windows Studio workspace | No | provided by Windows | `C:\Users\user\AppData\Local` |
| `USERPROFILE`, `PATH` | `USERPROFILE` adds Scoop MinGW paths to `PATH`; `PATH` is used to find CMake and the compiler | No | provided by Windows | `C:\Users\user` |
| `XDG_DATA_HOME`, `HOME` | Base for the Linux Studio workspace and `install.sh` default prefix (`$HOME/.local`) | No | `$HOME/.local/share`, `$HOME` | `/home/user/.local/share` |

## Database, migrations and external services

- **Database and migrations**: none. The project uses no database, ORM, migrations, Docker or
  application backend.
- **Local data**:
  - `config.ini` — runtime configuration;
  - `<stem>.game_path.txt` - selected game path sidecar for each executable, written by Studio
    in the root and `build/Release` and used by the runtime (legacy `game_path.txt` is also read
    as a fallback); ignored by Git;
  - `nand/` — saves and NAND data mapped to a host folder in the working directory (it is not
    a raw NAND image);
  - `native_runtime.log` — runtime log, truncated on every start in the working directory;
  - `native_screenshot.bmp` — final screenshot (and periodic every 5 s on Windows);
  - `logs/compilazione-<timestamp>-<pid>.log` — Windows Studio build log;
  - Studio workspace — extracted runtime + `CMakeLists.txt` + `.studio-ready` (commit);
  - `TRACKING.md` — work status generated from `anywii-tracking.json` with
    `python3 tools/tracking_to_md.py`.
- **External services**:
  - **GitHub Releases API** `https://api.github.com/repos/ValerioMassimoDeCecco/make-wii-great-again/releases/latest`
    — used by the `Controlla aggiornamenti` button (requires network). On Windows the check
    (WinHTTP, 5 s timeout per phase) compares the version with `kStudioVersion` and requires the
    `MakeWiiGreatAgain_Studio_Setup.exe` asset with `size` and SHA-256 `digest`; if a new version exists
    the download starts immediately, is verified (size and SHA-256) and the installer runs with
    `/SILENT /NORESTART /RESTARTSTUDIO=1 /LOG`. On Linux (Qt Network, 8000 ms timeout) a prompt
    offers to open the release page, with no automatic download.
  - **GitHub download** — `installer/linux/build-appimage.sh` downloads linuxdeploy
    `1-alpha-20251107-1`, type2-runtime `20251108` and appimagetool `1.9.1`, verified with
    SHA-256 and stored in the cache.
  - **GitHub Actions** — builds, tests and release asset publishing (see [CI](#ci)).
- There is no telemetry, analytics, account or application credential. CI tokens (`GH_TOKEN`)
  are provided by GitHub Actions: do not put real values in versioned files.

## Development, build and deploy

### CMake options

| Option | Default | Effect |
| :--- | :--- | :--- |
| `WII_BUILD_TESTS` | `ON` | Enables `enable_testing()`, test targets and `MakeWiiGreatAgain_Tests` |
| `WII_VERBOSE_BUILD_LOG` | `OFF` | Verbose diagnostics: MSVC `/showIncludes` and `/VERBOSE`; GCC/Clang `-v -ftime-report` and linker `--verbose` |

`WII_BUILD_COMMIT` is computed by CMake (not a user option): it uses `git rev-parse HEAD` if Git
is available, otherwise `GITHUB_SHA`, otherwise `unknown`. The commit is embedded in
`make-wii-great-again`, `MakeWiiGreatAgain_Studio` and `Game_Native`, and CI verifies that release binaries contain
`GITHUB_SHA`.

### Build targets

| Target | Type | Notes |
| :--- | :--- | :--- |
| `make-wii-great-again` | Executable | AOT CLI (`src/recompiler/main.cpp`, `cli_main.cpp`); links `bcrypt` on Windows, `OpenSSL::Crypto` and `Threads::Threads` on Linux |
| `WiiNativeRuntime` | `INTERFACE` library | Adds `include/` and runtime dependencies (`bcrypt` on Windows; crypto, SDL2, Threads on Linux) |
| `Game_Native` | Executable | Created only if the root contains a `.cpp` with the `Make Wii Great Again AOT Recompiler (file principale)` or `(file parte)` marker; `OUTPUT_NAME` = main file stem; uses `native_main.cpp` on Windows, `native_main_linux.cpp` on Linux |
| `MakeWiiGreatAgain_Studio` | Executable | GUI: Windows Win32 with WinHTTP updater and static MSVC CRT; Linux Qt 6 Widgets/Network |
| `MakeWiiGreatAgain_Tests` | Custom target | Builds all regression tests and `rel_runtime_compile_check`; on Windows adds the D3D12 tests |
| `rel_runtime_compile_check` | `OBJECT` library | Compile-only check of compatibility between `rel_runtime.hpp` and `wii_runtime.hpp` |

With non-MSVC generators outputs go to `<build>/Release`.

### Manual game build

The root `CMakeLists.txt` looks for generated files in the repository root: run `make-wii-great-again` from
the root (or point the output to a path in the root) before building `Game_Native`.

```powershell
# Windows (MSVC build already configured)
.\build\Release\make-wii-great-again.exe "C:\games\game.dol"
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target Game_Native
# executable: build\Release\game.exe
```

```bash
# Linux (build already configured)
./build-linux/Release/make-wii-great-again "/home/user/games/game.dol"
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --parallel --target Game_Native
# executable: build-linux/Release/game
```

A manual build from the root on Linux requires Qt 6 at configure time; without Qt 6, recompile
games from the Studio workspace.

### Packages and releases

**Windows installer (Inno Setup)**

```powershell
$version = "0.5.0"
$studio = (Resolve-Path build/Release/MakeWiiGreatAgain_Studio.exe).Path
New-Item -ItemType Directory -Force build/installer | Out-Null
$env:WII_STUDIO_VERSION = $version
$env:WII_STUDIO_EXE = $studio
& "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" "/O$((Resolve-Path build/installer).Path)" installer\MakeWiiGreatAgainStudio.iss
# output: build\installer\MakeWiiGreatAgain_Studio_Setup.exe
```

`installer/MakeWiiGreatAgainStudio.iss` requires `WII_STUDIO_VERSION` and `WII_STUDIO_EXE`; `AppId` is
`MakeWiiGreatAgain.Studio`.

**Linux AppImage**

```bash
bash installer/linux/build-appimage.sh \
  build-linux/Release/MakeWiiGreatAgain_Studio \
  build/appimage/MakeWiiGreatAgain_Studio-x86_64.AppImage
```

The script requires an x86-64 ELF and the Qt 6 plugin `platforms/libqxcb.so` (it searches
`QT_PLUGINS_DIR`, then `qmake6 -query QT_INSTALL_PLUGINS`, then `/usr/lib*/**/qt6/plugins`),
downloads the tools pinned with SHA-256 and creates a type 2 AppImage with an `AppRun` that runs
`$HERE/usr/bin/MakeWiiGreatAgain_Studio "$@"`.

**Release procedure**

1. Update `kStudioVersion` in `src/gui/studio_version.hpp` (currently `0.5.3`).
2. Optionally add `.github/release-notes/<tag>.md` (e.g. `.github/release-notes/v0.5.0.md`).
3. Create the annotated tag `v<kStudioVersion>` on the commit and push commit and tag.
4. CI rejects tags other than `v<kStudioVersion>`, verifies that the binaries contain the
   commit and publishes the release.

### CI

`.github/workflows/windows-build.yml` runs on pushes to any branch and `v*` tags, on pull
requests and on `workflow_dispatch`; it defines these jobs:

| Job | Runner | Activity |
| :--- | :--- | :--- |
| `build` | `windows-latest` | Configures (tests OFF, verbose log), builds `MakeWiiGreatAgain_Studio`, verifies tag/commit, creates the installer with Inno Setup 6.7.1, runs a double-install and uninstall smoke test; artifacts `Make-Wii-Great-Again-Studio-Setup-Windows` and `Make-Wii-Great-Again-Studio-Windows-Exe` |
| `appimage` | `ubuntu-latest` | Installs apt dependencies, configures `build-linux` with tests ON, builds, runs `ctest`, verifies that Studio is an ELF containing `GITHUB_SHA`, creates the AppImage, runs a smoke test with `xvfb-run ... --appimage-extract-and-run` and checks `.studio-ready`, tests `install.sh`; artifact `Make-Wii-Great-Again-Studio-AppImage` |
| `tests` | `windows-latest` | Configures `build-tests` with tests ON, builds `MakeWiiGreatAgain_Tests` and runs `ctest -C Release` |
| `release-assets` | `windows-latest` | `v*` tags only, after `build` and `appimage`: creates the release or updates notes from `.github/release-notes/<tag>.md` (otherwise `--generate-notes`) and uploads `MakeWiiGreatAgain_Studio_Setup.exe` and `MakeWiiGreatAgain_Studio-x86_64.AppImage` with `--clobber` |

`.github/workflows/tracking.yml` on pushes to `main` regenerates `TRACKING.md` from
`anywii-tracking.json` with `python3 tools/tracking_to_md.py` and commits it (`[skip ci]`); on
pull requests it checks `git diff --exit-code -- TRACKING.md`.

## Commands and usage

Make Wii Great Again exposes no network API and no public libraries: the interfaces are the `make-wii-great-again`
CLI, the Make Wii Great Again Studio GUI, the generated game executable and the CMake targets.

### make-wii-great-again CLI

```text
make-wii-great-again <file.dol|file.wbfs|file.iso|file.rvz> [output.cpp] [--symbols <map_file>] [--split N|auto]
```

| Argument | Description |
| :--- | :--- |
| `<file>` | `.dol`, `.wbfs`, `.iso`, `.rvz`, or an optical device (Windows `X:` / `\\.\X:`, Linux `/dev/sr0..7`, `/dev/cdrom`, `/dev/dvd`) |
| `output.cpp` | Optional; defaults to `<stem(input)>.cpp` in the current directory. The stem keeps spaces, parentheses and commas, replaces invalid, control and `;` characters with `_`, strips trailing dots/spaces and uses `game` if the stem is empty or the input is a device |
| `--symbols <map_file>` | Optional symbol map (CodeWarrior, Ghidra, Dolphin) |
| `--split N\|auto` (also `--split=N\|auto`) | Number of translation units; `auto` (default) computes the minimum needed to keep generated C++ below `1536 KiB` per TU. If `N` is below the minimum it is increased. With split > 1 it generates `<stem>.cpp`, `<stem>_1.cpp` … `<stem>_N-1.cpp` and `<stem>_shared.hpp` |

- No arguments: prints usage and exits with code 1.
- Unloadable input: `Impossibile caricare il file DOL/WBFS/ISO/RVZ specificato.` and exit code 1.
- RVZ: `None` compression only; otherwise `[RVZ] Compressione non-None non supportata`.
- Before writing, the CLI removes previous generated files from the output folder recognized by
  the marker or by the `<stem>_N.cpp`/`<stem>_shared.hpp` pattern.

```powershell
# Windows (MSVC)
.\build\Release\make-wii-great-again.exe "C:\games\game.dol"
.\build\Release\make-wii-great-again.exe "C:\games\game.rvz" game.cpp --split auto
.\build\Release\make-wii-great-again.exe "C:\games\game.iso" --symbols symbols.map --split 4
.\build\Release\make-wii-great-again.exe "\\.\D:"
```

```bash
# Linux
./build-linux/Release/make-wii-great-again "/home/user/games/game.dol"
./build-linux/Release/make-wii-great-again "/home/user/games/game.rvz" game.cpp --split 4
./build-linux/Release/make-wii-great-again /dev/sr0
```

### Make Wii Great Again Studio

**Launch**

```powershell
# Windows (default per-user installation)
& "$env:LOCALAPPDATA\Programs\Make Wii Great Again Studio\MakeWiiGreatAgain_Studio.exe"
# with a preselected file
& "$env:LOCALAPPDATA\Programs\Make Wii Great Again Studio\MakeWiiGreatAgain_Studio.exe" "C:\games\game.rvz"
```

```bash
# Linux (installed in ~/.local)
~/.local/bin/MakeWiiGreatAgain_Studio
~/.local/bin/MakeWiiGreatAgain_Studio "/home/user/games/game.rvz"
```

**Interface**

- Windows: `Sfoglia file`, `Ricompila in EXE`, `Avvia gioco`, `Controlla aggiornamenti`,
  `Annulla` buttons; output area shows only the completion percentage with a proportional
  progress bar; file labels `.wbfs · .iso · .rvz · .dol`. The full build log is written to
  `logs/compilazione-<timestamp>-<pid>.log` and kept in memory; `Copia log` (`Ctrl+C`),
  styled like Studio, appears only after errors or a failed build.
- Linux (Qt 6): `Sfoglia file`, `Ricompila nativo Linux`, `Avvia gioco`,
  `Controlla aggiornamenti` buttons; output area shows only the completion percentage with a
  proportional progress bar; the full log stays in memory and `Copia log` appears only after
  errors or a failed build.
- Both accept `.dol`, `.wbfs`, `.iso`, `.rvz`, optical devices, drag & drop and a path as the
  first command-line argument.

**Recompilation pipeline**

1. Runs `make-wii-great-again` in-process with `--split=<physical core count>`.
2. Writes `<stem>.game_path.txt` in the root and in `build/Release`; for `.dol` inputs it copies
   the file to `build/Release/<stem>.dol` (plus the legacy `boot.dol` alias), for disc images it
   leaves the image path in `<stem>.game_path.txt`.
3. Configures CMake: if `build/CMakeCache.txt` is missing it configures with
   `-DCMAKE_BUILD_TYPE=Release -DWII_VERBOSE_BUILD_LOG=ON` (Windows tries the Ninja, MinGW
   Makefiles and default generators in order; Linux uses the default generator); if the cache
   exists it still reconfigures with `-DWII_VERBOSE_BUILD_LOG=ON` (on Windows with
   `--trace-expand`). Then it builds the `Game_Native` target.
4. The resulting executable is `build/Release/<stem>.exe` (Windows) or `build/Release/<stem>`
   (Linux). `Avvia gioco` launches it with the working directory set to the executable's
   folder.

Without a repository checkout, Studio extracts the embedded runtime and `CMakeLists.txt` into
the workspace described in [Installation](#installation).

### Game executable

```powershell
# Windows
.\build\Release\game.exe
.\build\Release\game.exe "C:\games\game.rvz"
```

```bash
# Linux
./build-linux/Release/game
./build-linux/Release/game "/home/user/games/game.rvz"
```

**Game lookup**: `argv[1]`, then `WII_GAME_PATH`; if empty, `LoadDol` tries `gamePath`, the
per-executable sidecar `<stem>.game_path.txt` (executable folder, then current directory),
`<stem>.dol` (executable folder, then current directory), legacy `game_path.txt`, `boot.dol`,
`./boot.dol`, `../boot.dol`, `../../boot.dol` and, on Windows only, the hardcoded legacy path
`C:/Users/Valerio/Desktop/make-wii-great-again/boot.dol`.

**Working directory**: `config.ini`, `game_path.txt`, `boot.dol`, `nand/`, `native_runtime.log`
and `native_screenshot.bmp` are relative to the current directory. Studio launches the game from
the executable's folder (`build/Release`).

**Controls and exit**

- `F9` = RESET button (STM event `/dev/stm/eventhook`); `F10` = close the runtime.
- Closing the window sends a POWER event to STM; if the game does not terminate within 2000 ms
  the runtime closes anyway.
- `WII_QUIT_AFTER` and `WII_EXIT_MS` force exit after N frames or N milliseconds.
- `native_runtime.log` is truncated on every start; `native_screenshot.bmp` is saved every 5 s
  and on exit on Windows, only on exit on Linux (if a frame/XFB exists).
- On Windows the window shows the Wiimote LEDs and rumble state in the title bar.

### Input

**Keyboard** (same mapping on Windows and Linux; on Linux it requires window focus):

| Wii action | Keys |
| :--- | :--- |
| A | `Enter`, `Space`, `K` |
| B | `Backspace`, `RShift`, `L`, `B` |
| 1 / X | `Q`, `U`, `1` |
| 2 / Y | `E`, `I`, `2` |
| Plus | `P`, `M`, `F1` |
| Minus | `Tab` |
| Home | `Esc`, `H` |
| D-pad | Arrow keys |
| Nunchuk stick | `W`/`A`/`S`/`D` |
| Right stick | Numpad `8`/`4`/`2`/`6` |
| C / L | `LShift` or `C` |
| Z / R | `Ctrl` or `Z` |
| ZL | `R` |
| ZR | `F` |
| STM reset / close | `F9` / `F10` |

**Mouse** (slot 0): left = A, right = B, middle = Plus, X1 = Z, X2 = C. Movement moves the IR
pointer and generates synthetic MotionPlus gyro and shake; clicking also updates the IR state.

**Controllers**

- Windows: XInput slots 0–3 (slot 0 = Wiimote + nunchuk; A/B/X/Y, LB/RB, triggers, Start/Back,
  D-pad, left stick → nunchuk, right stick → IR/gyro); DualSense via direct HID with equivalent
  mapping; rumble/LED feedback through XInput or HID.
- Linux: SDL2 GameController 0–3 with equivalent mapping (A/B, X→1/X, Y→2/Y, Start/Back, LB/RB,
  triggers, left stick → nunchuk, right stick → IR/gyro); rumble via SDL.
- The runtime also exposes virtual GameCube PADs (SI registers): slot 0 always connected, slots
  1–3 connected if the respective controller is present; buttons derive from the same slot
  state.

**Deterministic input script (`WII_INPUT_SCRIPT`)**

Format: one hex mask per line; frame `N` (0-based, one line per frame) uses the N-th valid
line; empty lines, lines starting with `#` and non-hex lines are ignored. While the script is
active, keyboard and mouse are ignored for slot 0; once the lines are exhausted slot 0 stays
neutral.

| Bit | Button | Bit | Button |
| :--- | :--- | :--- | :--- |
| 0 | A | 10 | D-pad right |
| 1 | B | 11 | C |
| 2 | 1 | 12 | Z |
| 3 | 2 | 13 | ZL |
| 4 | Plus | 14 | ZR |
| 5 | Minus | 15 | X |
| 6 | Home | 16 | Y |
| 7 | D-pad up | 17 | L |
| 8 | D-pad down | 18 | R |
| 9 | D-pad left | | |

```text
# frame 0: neutral
00000000
# frame 1: A (bit 0)
00000001
# frame 2 and 3: A + Plus (bit 0 + bit 4)
00000011
00000011
```

Timing difference: on Linux the script advances on every `Poll`; on Windows it is tied to
`xfbSeq` (one line per presented XFB frame).

## Tests and linting

Tests are C++ and are registered with CTest when `WII_BUILD_TESTS=ON` (default).

```powershell
# Windows: configure, build and run
cmake -S . -B build-tests -A x64 -DWII_BUILD_TESTS=ON
cmake --build build-tests --config Release --target MakeWiiGreatAgain_Tests
ctest --test-dir build-tests -C Release --output-on-failure
```

```bash
# Linux
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release -DWII_BUILD_TESTS=ON
cmake --build build-linux --parallel --target MakeWiiGreatAgain_Tests
ctest --test-dir build-linux --output-on-failure
# single test:
ctest --test-dir build-linux -R gx_runtime --output-on-failure
```

| CTest test | Scope | Platform |
| :--- | :--- | :--- |
| `build_log` | Build log and log filter | All |
| `studio_version` | Studio version/tag/installer URL parsing | All |
| `wiimote_feedback` | Wiimote feedback (rumble/LED) | All |
| `asset_formats` | U8/TPL/BRRES/BRLYT asset parsers | All |
| `system_ios` | IOS/Starlet HLE | All |
| `input_script` | Input script parser | All |
| `audio_ax` | AX audio HLE | All |
| `gx_visual` | GX: rasterization and visual output | All |
| `gx_runtime` | GX: runtime and state | All |
| `libogc_resolver` | libogc symbol resolution | All |
| `ppc_compat` | PowerPC lifter/FPU compatibility | All |
| `lifter_diagnostics` | Lifter diagnostics | All |
| `disc_reader` | Disc image reading (WBFS/ISO/RVZ) | All |
| `gx_d3d12`, `gx_d3d12_gpu`, `gx_d3d12_renderer` | GX D3D12 backend (`gx_d3d12_renderer` skips with code 77 if unavailable) | Windows only |
| `rel_loader` | REL loader with synthetic REL generated by Python | With Python 3 only |
| `codegen_split` | End-to-end codegen (`--split 1`, `--split 2`, automatic split) | With Python 3 only |

- `rel_runtime_compile_check` is a compile-only `OBJECT` library, not a CTest test.
- `tests/test_rvz.cpp` exists but is **not** registered in `CMakeLists.txt` and uses a hardcoded
  path: it is not run by CTest.
- No linter or formatter is configured, and CI has no lint job. For build diagnostics use
  `-DWII_VERBOSE_BUILD_LOG=ON`; for style, follow the existing code.

## Common issues

- **`Impossibile caricare il file DOL/WBFS/ISO/RVZ specificato.`** — missing, corrupt or
  unsupported file. For RVZ check that compression is `None` (log
  `[RVZ] Compressione non-None non supportata`); WBFS/ISO/RVZ must be Wii disc images with a
  DATA partition (the update partition is not mounted); the DOL must not be an `.exe` or a
  GameCube DOL.
- **Studio cannot find CMake or the compiler** — install CMake ≥ 3.20 and a C++20 toolchain in
  `PATH`. On Windows Studio tries the Ninja, MinGW Makefiles and default generators and adds
  `%USERPROFILE%\scoop\apps\mingw\current\bin` and `%USERPROFILE%\scoop\shims` to `PATH` if
  present. Studio packages do not include CMake or a compiler.
- **Game build fails or `Game_Native` is missing** — check the log (`logs/compilazione-*.log`
  on Windows, the log panel on Linux). `Game_Native` exists only if the project root contains a
  `.cpp` with the marker on its first line; regenerate with Studio or `make-wii-great-again`. The
  executable name derives from the input file stem.
- **`config.ini` ignored** — the runtime only looks for `config.ini`, `../config.ini`,
  `../../config.ini` (plus the hardcoded legacy path on Windows); check the
  `[CONFIG] Provo path: ...` and `[CONFIG] File configurazione aperto: ...` log lines. Unknown
  keys and `irSensitivity`/`stickDeadzone`/`nandDirectory`/`dataDirectory` are not read.
- **Windows update unavailable** — network access to `api.github.com` and `github.com` is
  required, plus a release with the `MakeWiiGreatAgain_Studio_Setup.exe` asset exposing `size` and
  SHA-256 `digest`; if metadata is missing or download/verification fails Studio shows an
  error. On Linux `Controlla aggiornamenti` only opens the release page.
- **Graphics or dump issues on Windows** — if D3D12 fails to initialize, the runtime falls
  back to CPU/WARP; to force the software rasterizer use `gx_backend=cpu` or
  `WII_GX_BACKEND=cpu`. `WII_XFB_DUMP` is ignored with D3D12 (`[d3d12] WII_XFB_DUMP non
  disponibile con renderer D3D12: dump XFB grezzo ignorato`): use the CPU backend or
  `WII_PRESENT_DUMP`. On Linux the backend is always CPU: `gx_backend`/`WII_GX_BACKEND` have no
  effect and there is no Vulkan backend.
- **Missing screenshots or dumps** — `WII_DUMP_FRAME` alone does not save any BMP:
  `WII_PRESENT_DUMP` is required. `WII_PRESENT_DUMP` alone saves periodically (500 ms
  throttle). `WII_SCREENSHOT_PATH` on Linux is written only on exit. Relative paths are resolved
  against the working directory; if no frame/XFB has been presented the screenshot is skipped.
- **Input not responding** — with `WII_INPUT_SCRIPT` active keyboard and mouse are ignored for
  slot 0 and, once the script is exhausted, slot 0 stays neutral. Check that the window has
  focus (keyboard on Linux) and that the controller is on slot 0. The script advances on every
  `Poll` on Linux and on every XFB frame on Windows.
- **Nunchuk/Classic not recognized** — the versioned `config.ini` has no `extension`: the
  default is `nunchuk`. Set `extension=none` or `extension=classic` (lowercase) in the
  `config.ini` of the working directory.
- **`MakeWiiGreatAgain_Tests` fails without Python 3** — without Python 3 at configure time
  `test_codegen_split` is not created, but `MakeWiiGreatAgain_Tests` lists it as a dependency. Install
  Python 3 and reconfigure, or build individual test targets.
- **AppImage does not start** — if FUSE is unavailable use `--appimage-extract-and-run`; the
  AppImage is x86-64 and is built on `ubuntu-latest`.
- **Crash or freeze during gameplay** — inspect `native_runtime.log` in the working directory.
  A report needs the data required by `docs/COMPATIBILITY.md`: DOL or disc name, a log with
  `[HOOKS]`, `[VI]`, `[PROF]`, `[CRASH]`, a screenshot and a full `[PROF]` line.

## Contributing and license

- **License**: GNU General Public License v3.0 (`LICENSE`). Contributions and derivatives are
  distributed under the same terms.
- **Reports**: open an issue on the repository
  `https://github.com/ValerioMassimoDeCecco/make-wii-great-again`; for compatibility issues attach the data
  listed in [Known limits and compatibility](#known-limits-and-compatibility).
- **Code changes**:
  1. work on a dedicated branch, one change per pull request;
  2. configure with `WII_BUILD_TESTS=ON`, build and run `ctest` on the affected platform;
  3. do not commit generated or build files (`build/`, `build-linux/`, `logs/`, `nand/`,
     `game_path.txt`, `<stem>.cpp`/`.hpp` in the root are in `.gitignore`);
  4. if you change `anywii-tracking.json`, regenerate `TRACKING.md` with
     `python3 tools/tracking_to_md.py` (CI checks that they match);
  5. for release-changing changes, update `kStudioVersion` in `src/gui/studio_version.hpp` and,
     if needed, `.github/release-notes/<tag>.md`;
  6. no linter/formatter is configured: keep the style of the surrounding code.
- **Internal references**: `docs/EXECUTION_MODEL.md` describes the execution model,
  `docs/COMPATIBILITY.md` the compatibility status, `TRACKING.md` the work progress. Some parts
  of `docs/` are outdated compared to the code: when in doubt, the code is the source of truth.

Repository: <https://github.com/ValerioMassimoDeCecco/make-wii-great-again> ·
Release: <https://github.com/ValerioMassimoDeCecco/make-wii-great-again/releases/latest>
