# Make Wii Great Again

## Mandatory workflow

- **Order of operations:** Match the skill routing table below **before** analyzing, hypothesizing, or editing. Then use CodeGraph to locate code, make the smallest change (Ponytail), check clangd diagnostics after C++ edits, and verify before claiming done.
- **CodeGraph (mandatory):** `.codegraph/` is present and must be used. Before grep/find or reading files to understand or locate code, run `codegraph explore "<symbol names or question>"` (or use the `codegraph_codegraph_explore` MCP tool when available). Name files/symbols in the query to get verbatim source with line numbers. Skip CodeGraph only if `.codegraph/` is missing.
- **Ponytail (mandatory):** Follow `.agents/rules/ponytail.md` on every task. Default to the smallest complete change, prefer the smallest clear fix over broad refactors, and in replies name what was skipped and any risk. Use ponytail skills (`/ponytail`, `/ponytail-review`, `/ponytail-audit`, etc.) when applicable.
- **Subagents (only when they save time):** Use parallel `subagent` calls for two or more independent, long-running pieces (broad analysis, large logs, independent verification). Do small lookups and edits directly. Give each subagent absolute paths, the exact question and the expected output, require file:line evidence, and never let two edit the same file.
- **LSP:** After editing C++, check clangd diagnostics before building. CodeGraph stays the first tool for locating code.
- **RTK:** Command output may be compressed. Use `rtk proxy <cmd>` when you need the full output.
- **Reverse engineering:** Ghidra tools are available only to the `reverse` agent. Use it when the original DOL/REL behavior matters.

## Skill routing (mandatory before acting)

Load the matching skill via tool **as your first action** when a trigger applies. Do not reason "from memory" first; if a skill conflicts with this repo's docs or conventions, the project's docs and conventions win.

- **Always (response style):** Keep `caveman` active (terse output, no filler; keep code, commands, paths, and real errors complete). Do not duplicate `caveman` instructions here.
- **`wii-recomp-1to1`** (`~/.agents/skills/wii-recomp-1to1`): **load before analyzing or editing** `wii_runtime.*`, `src/runtime/`, `src/recompiler/`, `include/gx_fifo.hpp`, Broadway/DOL/REL logic, Capstone disassembly (`tools/scratch/disasm_*`), `docs/evidence/*.log`, runtime divergences, or Dolphin-oracle validation — applies to debugging and existing code, not only new work.
- **`rea-game-recomp`** (`~/.agents/skills/rea-game-recomp`): **load before planning or editing** 1:1 game static recompilation, native loader, platform lifters, binary-hook work, or oracle/evidence workflow.
- **`build-run-log`**: use for building, running, and capturing game logs.
- **`wait-what`**: load and stop before the next patch if the same error happens twice, or if logs/runtime output contradict disassembly or assumptions.
- **`grill-me`**: load before editing only when requirements are ambiguous or an architectural decision is genuinely open.
- **`caveman-compress`**: use only for oversized raw notes, pasted docs, or uncompressed logs (`rtk proxy`); shell output is already handled by RTK.
- **`writing-for-agents`**: apply when editing `AGENTS.md` or agent-facing docs (short, imperative, no duplicated `SKILL.md` content).
- **`to-spec` (manual / user-invoked):** do not claim to have run it unless explicitly invoked. For non-trivial changes without it, write a 3-line plan (goal, files, verification) before editing.

## Build and test

Verified on Windows 11 (2026-12-25) with the installed LLVM-MinGW toolchain and `MinGW Makefiles`; binaries land in `<build-dir>/Release/`:

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DWII_BUILD_TESTS=OFF
cmake --build build --parallel --target MakeWiiGreatAgain_Studio   # also verified: make-wii-great-again, Game_Native
```

Tests (same toolchain; 13/14 passed on 2026-12-25, `system_ios` fails at `tests/test_system_ios.cpp:166`):

```powershell
cmake -S . -B build-tests -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DWII_BUILD_TESTS=ON
cmake --build build-tests --parallel --target MakeWiiGreatAgain_Tests
ctest --test-dir build-tests --output-on-failure
```

- MSVC / Visual Studio generator: `Game_Native` Release build verified; `MakeWiiGreatAgain_Studio` and `make-wii-great-again` currently fail on MSVC at `src/recompiler/main.cpp(70,73)` with `error C2589`/`C2059` (`std::max` vs `windows.h` min/max macros), so use the MinGW commands above on this machine.
- Linux: **not verified on this Windows machine.** CI commands from `.github/workflows/windows-build.yml` (Ubuntu job):

```bash
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  cmake g++ pkg-config qt6-base-dev libsdl2-dev libssl-dev xvfb
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release -DWII_BUILD_TESTS=ON
cmake --build build-linux --parallel
ctest --test-dir build-linux --output-on-failure
```

## Project layout

- `src/` — C++ core: `runtime/`, `recompiler/`, `gui/` (Windows Win32 Studio and Linux Qt6 Studio).
- `include/` — headers; `gx_fifo.hpp` is the GX (GPU) command parser, `native_renderer_d3d12.hpp` the Windows D3D12 backend, `native_renderer_sdl.hpp` the Linux SDL2 backend.
- `tools/` — Python helpers for building, launching and capturing (`run_game.py`).
- `installer/` — Windows Inno Setup installer and Linux AppImage/install helper.
- `tests/` — standalone C++ test programs.
- `CMakeLists.txt` — the cross-platform build; Release binaries land in `build/Release/` (Windows) or `build-linux/Release/` (Linux).
- Never read or edit generated data: `build/`, `nand/`, `run_out/`, `run_diag/`, `__pycache__/`, root `*.log` (except `docs/evidence/*.log`), `*.bmp`, `*.png`, `*.obj`, `*.exe`, `*.wbfs`, `*.dol`.
- One-off investigation scripts live in `tools/scratch/` (`disasm_*`, `check_*`, `compare_*`, `trace_*`, `test_*`, `find_*`, `search_*`): they are not part of the toolchain.
