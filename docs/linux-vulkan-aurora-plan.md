# Piano integrazione grafica Linux: Vulkan via Aurora/Dawn

Stato: Fase 1 (analisi), nessuna implementazione. Riferimento Aurora pinnato a `f77492f74b0a81895511220bafa6bdc7e8bb9734` (MIT).

## Obiettivo

Aggiungere un backend Vulkan separato basato su [Aurora](https://github.com/encounter/aurora) via Dawn su Linux, selezionabile a build time, senza alterare il comportamento di default, il path CPU Linux esistente (`SdlRenderer`) né il backend DirectX 12 Windows.

## Perché serve un adapter GX

Il FIFO GX guest standard non è compatibile 1:1 con il FIFO Aurora:

- `CP_REG_ARRAYBASE` (0xA0-0xAF) viene rifiutato: Aurora richiede `GX_AURORA_LOAD_ARRAYBASE` con host pointer.
- `CALL_DL` annidate: Aurora le ignora (`Ignoring nested GX_CMD_CALL_DL`), vanno espanse dall'adapter.
- Le scritture BP texture/TLUT/EFB-copy aggiornano solo lo stato shadow: mancano i metadata `GX_AURORA_LOAD_TEXOBJ` / `LOAD_TLUT` / `LOAD_COPY_*` (host pointer, dimensioni, formato, versione).
- Serve traduzione guest→host tramite `GuestToHost` e gestione invalidazione/versioni cache.

## Design proposto

- Nuovo adapter `AuroraGxFifoBridge`: legge il FIFO guest tramite tap read-only, espande le display list, converte gli array base, inietta i metadata texture/TLUT/copy dallo shadow BP + RAM guest, inoltra draw e vertici invariati al FIFO Aurora. La risoluzione texture/copy si ispira a `include/gx_d3d12_bridge.hpp`, senza condividere il renderer D3D12.
- Aurora gestisce EFB, XFB e presentazione: backend `BACKEND_VULKAN`, `allowCpuAdapter=false`, finestra SDL3 gestita da Aurora o superficie X11; Dawn su driver Vulkan Intel.
- Target Linux separato selezionato a build time; nessun effetto su default, CPU Linux e DX12 Windows.

## File

### Nuovi

- `include/aurora_gx_bridge.hpp` — adapter FIFO guest → FIFO Aurora
- `src/runtime/native_main_linux_aurora.cpp` — entrypoint Linux Vulkan (loop, input, audio, present, dump screenshot)
- eventuali wrapper input/audio SDL3 (`include/audio_sdl3.hpp`, `include/input_aurora.hpp`)
- helper/blocco CMake per Aurora/Dawn

### Modifiche a file condivisi (richiedono approvazione esplicita)

1. `CMakeLists.txt`:
   - opzione `WII_ENABLE_VULKAN_AURORA` default `OFF`;
   - se `ON`: richiede CMake >= 3.25, abilita linguaggio C, integra Aurora (FetchContent pinnato o `FETCHCONTENT_SOURCE_DIR_AURORA`) con `AURORA_ENABLE_DVD/CARD/THP=OFF`, `RMLUI=OFF`, Dawn Vulkan, SDL3 di sistema;
   - nuovo target Linux `Game_Native_Aurora` con gli stessi sorgenti generati `<input stem>*.cpp` + nuovo entrypoint;
   - con `OFF` nessun cambio di comportamento.
2. `include/gx_fifo.hpp`:
   - solo hook observer opzionale per tap del flusso FIFO grezzo (no-op se non impostato). Necessario perché `ProcessFifo()` consuma internamente `fifoStream` e `RawGxSink` non espone né byte FIFO né CP arraybase. Nessuna modifica a parsing, CPU o DX12.

### Non previste modifiche

`include/wii_runtime.hpp`, `src/recompiler/`, codice generato, `src/runtime/native_main.cpp`, `src/runtime/native_main_linux.cpp`, `include/config_manager.hpp`, `include/gx_d3d12_bridge.hpp`.

Limite noto: `src/gui/main_gui_qt.cpp` incorpora solo `native_main_linux.cpp`; i progetti esportati da Studio non avrebbero il target Vulkan finché non si tocca anche quello (fuori scope salvo richiesta).

## Dipendenze e ambiente

- Aurora via FetchContent a commit fisso (MIT).
- Dawn: tentare prima il pacchetto precompilato `encounter/dawn` Linux x86_64 previsto da Aurora; fallback build vendor. È la parte più pesante.
- SDL3 3.4.22 già presente; driver Intel (`intel_icd.json`, `intel_hasvk_icd.json`) presenti.
- Validation layers non ancora installate: da aggiungere in `~/.local/sysroot` e caricare con `VK_LAYER_PATH`/`VK_INSTANCE_LAYERS`.
- Audio/input: l'attuale `native_main_linux.cpp` usa SDL2; il nuovo entrypoint userà SDL3 (o X11 + SDL3) per evitare conflitti tra le due SDL. Eventi e variabili test (`WII_INPUT_SCRIPT`, `WII_PRESENT_DUMP`, `WII_QUIT_AFTER`, `WII_SCREENSHOT_PATH`) da mantenere compatibili.

## Fasi (un commit compilante per step)

1. Branch `vulkan-aurora` + opzione CMake e target stub; verifica build default OFF invariata e configure ON con Aurora/Dawn.
2. Hook tap FIFO in `gx_fifo.hpp` (no-op di default).
3. Adapter FIFO→Aurora con test progressivo (arraybase, draw, texture, TLUT, copy, display list), anche solo clear/headless.
4. Entrypoint `native_main_linux_aurora.cpp`: finestra, boot, input/audio, frame lifecycle, chiusura.
5. Parity feature: texture/TLUT/EFB copy/XFB/display list, screenshot dump, fix validazione.
6. Test completo, confronto DX12, verifica diff CPU/DX12.

## Rischi

- Copertura incompleta del FIFO guest (draw indicizzati, display list annidate, EFB copy, XFB): possibili differenze visive rispetto a DX12.
- Threading: gioco su thread CPU separato dal thread render; FIFO Aurora e lettura host pointer di MEM1/MEM2 richiedono sincronizzazione/modalità Drain; rischio race/crash.
- Prestazioni/validazione su GPU Intel; eventuali errori Dawn/Aurora upstream richiederebbero patch locali su Aurora pinnata.
- Licenza: Aurora MIT; l'adapter che riprende logica da `gx_d3d12_bridge.hpp` (GPL-3.0 già nel repo) va tenuto separato con attribuzione.
- Non testabile in questo ambiente: build/run DX12 Windows; il confronto screenshot richiede i file di riferimento DX12 forniti dall'utente.

## Verifica Fase 3

- Log adapter Vulkan Aurora: nome GPU Intel, rifiuto llvmpipe/lavapipe, `VK_ICD_FILENAMES` forzato.
- Validation layers attive, errori corretti e documentati.
- Boot/menu/gameplay/cutscene/HUD/effetti con più frame e screenshot; confronto visivo con riferimenti DX12.
- `git diff` finale: solo file nuovi + `CMakeLists.txt` (opzione OFF) + hook no-op in `gx_fifo.hpp`.

## Decisioni richieste prima di procedere

1. Approvi le due modifiche condivise (`CMakeLists.txt`, hook in `include/gx_fifo.hpp`)?
2. Confermi Linux-only per questa integrazione (DX12 Windows intatto) o serve anche un target Vulkan Windows?
3. Selezione a build time con target separato `Game_Native_Aurora` va bene, o vuoi anche `WII_GX_BACKEND=vulkan` a runtime dentro `Game_Native` (toccherebbe `native_main_linux.cpp`/`config_manager.hpp`)?
