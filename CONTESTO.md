Obiettivo
Far girare Need for Speed - Undercover (Europe) (Es,It).rvz in WiiRecomp senza crash, parità funzionale e parità visiva 1:1 con Wii; gameplay giocabile fino a gara reale. Non fermarsi a chiedere.
GPU portata da upstream D3D12 renderer reference (commit d5b1cc6dd7b72499a075814f61c52c39cec92f74, GPL-3.0), solo backend D3D12, riuso/adattamento originale. Licenza in `LICENSE` (GPL-3.0).
Repo / toolchain
Repo: C:\Users\Valerio\Desktop\wiirecomp. Release 0.5.0: nomi neutrali, sorgenti generati `<input stem>.cpp`/`<input stem>_N.cpp`/`<input stem>_shared.hpp` e eseguibile `<input stem>.exe` derivati dall'input, target CMake `Game_Native`. Riferimento D3D12 renderer pulito: upstream D3D12 renderer reference @ d5b1cc6.
Build: CMake Release + Ninja + LLVM-MinGW clang++ UCRT (C:/Users/Valerio/AppData/Local/Microsoft/WinGet/Packages/MartinStorsjo.LLVM-MinGW.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe/llvm-mingw-20261020-ucrt-x86_64/bin/c++.exe), _WIN32_WINNT 0x601.
Build: cmake --build build --config Release --target Game_Native -j 16 (workdir C:\Users\Valerio\Desktop\wiirecomp). PCH wii_types.hpp => modifica costa rebuild pieno (~3 min).
Test: cmake --build build --config Release --target test_gx_d3d12_renderer -j 16 poi .\build\Release\test_gx_d3d12_renderer.exe (312 controlli) e ctest --test-dir build -C Release --output-on-failure (include codegen_split).
ROM/docs: D:\Wii\Need for Speed - Undercover (Europe) (Es,It).rvz; docs autoritative C:\Users\Valerio\Downloads\files (RVZ_IMPLEMENTATION.md, rvz-docs-per-agente/).
Run: env WII_GAME_PATH='D:\Wii\Need for Speed - Undercover (Europe) (Es,It).rvz' WII_GX_BACKEND=d3d12 WII_EXIT_MS=... WII_SCREENSHOT_DIR=<wd> UC_DX_SPEC_SYNC=1; pulire WII_INPUT_SCRIPT/WII_RENDER_SCALE/WII_DUMP_FRAME/WII_QUIT_AFTER/WII_PRESENT_DUMP/WII_XFB_DUMP/WII_DIAG_PC. Eseguibile: `build\Release\Need for Speed - Undercover (Europe) (Es,It).exe`. Log native_runtime.log + native_stderr.log; screenshot frame_NNN.bmp ~ogni 6 s.
Driver adattivo: python tools\scratch\si_adaptive.py <wd> --play con env SI_RACE_HOLD/SI_MAX_SECONDS (opz. SI_RACE_SCALE, default non scritto). CWD shell di default = C:\Users\Valerio\Documents\Progetto predefinito (passare sempre workdir assoluto).
Stato codice (verificato questa sessione)
Build pulita OK; test_gx_d3d12_renderer 312/312; ctest 16/16 passati.
Port GPU D3D12 renderer header-only: include/gx_d3d12_types.hpp, d3d12_native_tev.hpp, d3d12_shaders_data.hpp, gx_d3d12_renderer.hpp, gx_d3d12_bridge.hpp (raw RawGxSink su GXCommandProcessor; nessun path GxHwTri). Shader patch riproducibili in tools/gx_shaders/ (smoke_static_texcoord.patch sha256 e5bd...2fec, tev_indirect_disabled_stage.patch sha256 a208...0c5) + embed_smoke_vs/ps.py --check --slangc C:\VulkanSDK\1.4.363.0\Bin\slangc.exe.
Runtime: PI/Hollywood/IOS/VI/DSP-AX HLE, AI DMA, fiber/guest threading, FP/PS parity, bctrl/lk fix rigenerato (86 TU), NaN-projection skip, EFB copy format fix, stack 16MB.
Blow-up gara (CAUSA CONFERMATA): dt guest clamp ~64 ms; a 13-15 fps host (frame ~67-77 ms) => dt=64 ms (4x Wii 16.7 ms) => fisica esplode (1850-1870 km/h, 3D NaN/cull, HUD solo). NON bug emulazione CPU/GPU.
Evidenza decisiva run_si32 (scala fissa 0.25): gara visibile fino a collisione -> Arrestato -> MISSIONE FALLITA, skipped=0, timer ~0.24x wall, 30 present/2s, exit 0. (si33 scala 0.5 invalido: blow-up prima della scrittura scala).
Modifiche fatte ora (pacing + cleanup, tutte in wiirecomp, non committate)
include/frame_pacing.hpp (NUOVO): kGuestFrameBudgetSec=1/60, kMinTimeScale=0.05, PacingScaleForWork(workSec), FramePacer::OnPresent() (tempo CPU thread gioco via QueryThreadCycleTime, calibrazione QPC ~5 ms; esclude sleep => menu restano scala 1.0).
include/wii_types.hpp: g_WiiTimeScale atomico sempre attivo + GetTimeBaseTicks() integra raw*scale (no ifdef/WII_TIME_SCALE_DIAG).
include/gx_d3d12_bridge.hpp: FramePacer pacer_; pacer_.OnPresent() su present riuscito in submitCopy(); rimossa strumentazione TEMP-PROF (usBp/usXf/usDraw/usCopy/usLayout/...).
include/gx_d3d12_renderer.hpp: rimossa TEMP-PROF (ProfScopeR/accum_* /render_calls/usDrawLoop/...), NativeStats torna ai campi originali.
include/audio_xaudio2.hpp: StreamSamples() fa sourceVoice->SetFrequencyRatio(clamp(g_WiiTimeScale,0.05,1.0)) con isteresi 0.03 (lastFreqRatio) per seguire produzione DMA AI in slow-mo.
src/runtime/native_main.cpp: rimosso polling time_scale.cfg, argomenti stats TEMP-PROF (br/sub), blocco WII_DIAG_STATE/[DIAGSTATE]/[THREAD]/[STACK]/[QUEUE]/[ALARM] e [DSPSTAT] finale. Restano prof gxcyc..., contatori AI DMA, [d3d12] stats base, log [DIAG]/[OK]/[DSP].
CMakeLists.txt: tolto WII_TIME_SCALE_DIAG.
tests/test_gx_d3d12_renderer.cpp: testFramePacing() (9 casi) + #include <limits>.
Verifica run
run_si32 (scala fissa 0.25, driver con SI_RACE_SCALE): PASS percorso completo fino a MISSIONE FALLITA, skipped=0.
run_si35 (pacing automatico, nuovo binario, SI_RACE_SCALE non impostato; log C:\Users\Valerio\AppData\Local\Temp\opencode\si35_driver.log, wd run_si35): NON ha raggiunto la gara. Sequenza: menu/cover lungo -> carriera/career_dialog loop -> difficulty @522s -> tastiera alias da ~552s a 798s -> max_seconds F10, exit 0. Nessun crash, skipped=0, ma bloccato su schermata tastiera.
Motivo pratico: dopo difficulty il driver va in fase=post_diff e tools/scratch/si_adaptive.py gestisce in post_diff solo loading_wii/race_hud/countdown/difficulty (non keyboard/save). La tastiera comparsa in post_diff non viene gestita.
Segnale pacing: durante tastiera stats mostrano ~6 present/2s (~3 fps), usgx ~107-114ms/2s-window (≈18ms/present), interp ~120M/2s, stepcyc alto => lavoro host ~333ms/frame => scala clampata a floor 0.05 (coerente). Quindi il pacing scala, ma la gara non è stata validata con pacing automatico.
Bug/limiti aperti (riprendere da qui)
Validare pacing automatico in gara: rifare run adattiva arrivando davvero alla gara. Serve o gestire keyboard/save anche in post_diff nel driver (tools/scratch/si_adaptive.py), oppure usare il flusso che porta a tastiera/save in fase menu (come si32) senza incastrarsi. Obiettivo prova: save passa, gara visibile fino a Arrestato/MISSIONE FALLITA, skipped=0, exit 0, scale auto <1 durante gara.
Save intermittente (flaky, causa ignota): si34 bloccato su 2a schermata salvataggio (NAND completo, 84 linee IPC, A ricevuti) ; si34b bloccato su 1a (ANFS U troncato 851968 B, 82 linee IPC). si31/32/33 ok. Sospetto thread/fiber guest o race timing save; non indagato. Con WII_DIAG_STATE rimosso non c'è più diagnostica thread pronta.
Non verificati: audio SetFrequencyRatio a orecchio; budget 1/30; parità visiva 1:1 vs Dolphin su tutte le schermate.
Limiti noti: copyErr=1480 (EFB copy rect fuori valid_region in gara, scartate); copia depth EFB non implementata; quantizzazione RGBA6 solo su copie EFB (non draw); texture EFB-copy non invalidate su overwrite RAM guest (shortcut); array NBT3 disabilitato; mutex bridge tenuto durante render/present; WII_XFB_DUMP ignorato in D3D12 renderer.
Distribuzione: decidere licenza WiiRecomp (GPL-3.0 compatibile con D3D12 renderer) prima di distribuire.
File chiave
Codice nuovo/modificato pacing: include/frame_pacing.hpp, include/wii_types.hpp, include/gx_d3d12_bridge.hpp, include/gx_d3d12_renderer.hpp, include/audio_xaudio2.hpp, src/runtime/native_main.cpp, tests/test_gx_d3d12_renderer.cpp, CMakeLists.txt.
Runtime/core: include/wii_runtime.hpp, include/ios_ipc.hpp, include/gx_fifo.hpp, include/ppc_fpu.hpp, include/ppc_lifter.hpp, include/input_manager.hpp.
Driver/log run: tools/scratch/si_adaptive.py; temp C:\Users\Valerio\AppData\Local\Temp\opencode\si32_* (riferimento buono), si35_* (ultimo, bloccato tastiera).
Doc stato: CONTINUATION.md (aggiornato fino a si35).
Prossimo passo concreto
FATTO (solo driver, non verificato in run): tools/scratch/si_adaptive.py ora gestisce in post_diff anche dialog/career_dialog (DOWN+A), save (A) e keyboard (stessa sequenza alias del menu con kb_armed); py_compile OK. Ambiente attuale Linux senza build/ROM/template: impossibile eseguire la run.
Da fare su PC Windows: rilanciare si35-like (SI_RACE_HOLD=120 SI_MAX_SECONDS=800, SI_RACE_SCALE non impostato) e confermare gara completa con pacing auto (save passa, gara visibile fino a missione fallita, skipped=0, exit 0, scala auto <1 in gara).
Se save-hang ricompare, riaggiungere diagnostica thread minima temporanea (poi rimuovere) per vedere thread/fiber attivi.
Poi verifica audio ratio e confronto Dolphin mirato.
Saltato/non verificato: run gara con pacing automatico (si35 non ci è arrivato), ascolto audio in slow-mo, budget 1/30, 1:1 Dolphin. Rischio: il floor 0.05 porta a ~3 fps su schermate pesanti (giocabile ma lento) e il save-hang intermittente può bloccare qualsiasi run; copyErr=1480 ancora aperto.
