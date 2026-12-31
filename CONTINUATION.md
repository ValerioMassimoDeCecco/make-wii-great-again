# D3D12 renderer GPU port in Make Wii Great Again — stato e cronologia (29/12/2026)

## Obiettivo
Far girare "Need for Speed - Undercover (Europe) (Es,It).rvz" in Make Wii Great Again senza crash, con parità funzionale (audio/input/ecc.) e parità visiva 1:1 con Wii, integrando il GPU di `upstream D3D12 renderer reference` (port nativo D3D12, commit `d5b1cc6dd7b72499a075814f61c52c39cec92f74`, GPL-3.0) nel runtime Make Wii Great Again. Il port riusa/adatta l'originale (nessun renderer parallelo); `upstream D3D12 renderer reference` resta pulito a `d5b1cc6`. Documenti RVZ autoritativi in `C:\Users\Valerio\Downloads\files` (`rvz-docs-per-agente`, `RVZ_IMPLEMENTATION.md`).

## Repo, build, test
- Make Wii Great Again: `C:\Users\Valerio\Desktop\make-wii-great-again` (git presente, modifiche non committate). Toolchain: CMake Release + LLVM-MinGW clang++ (Ninja).
- Release 0.5.0: rimossi tutti i riferimenti ai nomi legacy da contenuti e nomi file; sorgenti generati e eseguibile derivano lo stem dall'input (helper `RecompilerOutputStem` in `include/recompiler_api.hpp`); pulizia dei sorgenti generati precedenti tramite marcatore in prima riga; CMake (root e template Studio Win/Qt) riconosce i file dal marcatore e imposta `OUTPUT_NAME` allo stem del file principale (target resta `Game_Native`).
- Build runtime: `cmake --build build --config Release --target Game_Native -j 16` (`include/gx_fifo.hpp` e' nel PCH: modifica = rebuild ~176 s).
- Build test: `cmake --build build --config Release --target test_gx_d3d12_renderer -j 16`, eseguibile `build\Release\test_gx_d3d12_renderer.exe`.
- Test: `ctest --test-dir build -C Release --output-on-failure -E "rel_loader|codegen_split"` → **16/16 passati**, incluso `gx_d3d12_renderer` (252 controlli CPU/bridge/FIFO + 39 GPU = 291; SKIP_RETURN_CODE 77 senza D3D12).
- **Stato attuale (29/12/2026, verificato)**:
  - `Game_Native.exe` ricostruito pulito dopo il fix lifter `bctrl` (86 TU rigenerate, vedi sotto); rimosse tutte le strumentazioni diagnostiche temporanee (`WII_DIAG_PC`, ring `Trace/DbTrace`, watchpoint, dump `[BT]/[REG]/[STK]/[TR]`, `trace_dump.bin`) da `src/runtime/native_main.cpp` e `include/wii_runtime.hpp`. Restano solo gli hook `[DIAG]` preesistenti del generatore (`src/recompiler/main.cpp`: `crt0`, `video_init`, `con_initex`, `video_setnextfb`) e l'env voluto `UC_DX_SPEC_SYNC`.
  - Test: `ctest --test-dir build -C Release --output-on-failure -E "rel_loader|codegen_split"` → **16/16 passati** (incl. `gx_d3d12_renderer` 291 controlli, `lifter_diagnostics`, `ppc_compat`, `system_ios`, `disc_reader`).
  - Run pulita `run_si12` (exe corretto, 256 s, con NAND copiato): exit 0 via F10, 2506 righe di log, nessun `[WARN] Branch indiretto non valido`, nessun crash; `draws=10072034 verts=81870408 skipped=0 drawErr=0 copyErr=0 palErr=0 packets=160679 presents=9120 copies=151559 texDecodes=1172 texHits=14550571 texEvict=0 pending=4503 | gpu presents=9120 textures=1203 states=36 validation=0`. Percorso: boot → avvisi → cover → MENU PRINCIPALE + dialogo alias → CARRIERA → INIZIA CARRIERA → dialogo "È necessario creare un nuovo ALIAS..." (il NAND copiato non viene riconosciuto come salvataggio, causa non indagata).
  - Run fresca adattiva `run_si13` (senza NAND, 900 s): exit 0 via F10, nessun errore (`draws=54521307 ... presents=10520 ... drawErr=0 copyErr=0 palErr=0`). Il driver premeva `LEFT x4 + A` sul menu principale: il carosello a 4 voci è ciclico (CARRIERA → GARA VELOCE → OPZIONI → MULTIGIOCATORE → CARRIERA); partendo da CARRIERA una pressione persa durante la dissolvenza ha lasciato l'evidenziazione su GARA VELOCE e `A` ha aperto "SELEZIONA GARA VELOCE" (Sprint), schermata sconosciuta al driver. Fix driver: riconoscimento della voce evidenziata (`mlabel_*`) e navigazione di un solo passo per frame; template `quickrace` con `B` per tornare al menu.
  - Run fresca adattiva `run_si14` (senza NAND, driver corretto): superata; cronologia successiva in "Sessione 2026-12-29 (seguito)" sotto.
  - Fix NaN-projection (`gx_d3d12_bridge.hpp` `buildDraw`): i draw con matrice di proiezione non finita (quad 2D con NaN emessi dall'overlay HOME) vengono saltati in silenzio e contati in `skippedPrimitives` (l'hardware li clippa). Non e' un bug di emulazione: niente fast-math, x86/PPC IEEE identici; l'overlay HOME si disegna correttamente. Aggiunti 2 controlli in `test_gx_d3d12_renderer` (`testBridgeHooks`): 291 controlli.
  - Run storiche: `run_si4` (240 s, `input_si4.txt`): exit 0, `draws=15516997 ... presents=4153 ... drawErr=0 copyErr=0 palErr=0`, splash → dialogo 1 → dialogo 2 → "Salvataggio. Non toccare..." → tastiera "INSERISCI NOME". `run_si3` (200 s, script esaurito a ~32 s): exit 0, `draws=4993965 ... presents=8526 ...`, "Premi A" → nero → video attract a blocchi → splash → "Premi A".
- Run NFS (workdir temporaneo): env `WII_GAME_PATH='D:\Wii\Need for Speed - Undercover (Europe) (Es,It).rvz'`, `WII_GX_BACKEND=d3d12|cpu`, `WII_EXIT_MS=...`, `WII_INPUT_SCRIPT='C:\Users\Valerio\Desktop\make-wii-great-again\tools\scratch\input_lateA.txt'`, `WII_SCREENSHOT_DIR=<workdir>` (in `d3d12` 1904x1041; in CPU 640x480), `WII_RENDER_SCALE` (default 1.0), `UC_DX_SPEC_SYNC=1` (PS TEV compilata in modo bloccante). Log: `native_runtime.log`.

## Architettura del port (header-only, GPL-3.0, commit D3D12 renderer citato in testa)
- `include/gx_d3d12_types.hpp`: data model portato (texture, trasformazioni, decodifica vertici/indici, `Shared<T>` COW, `DrawUniform`, `copy_scale_words`, viewport/scala).
- `include/gx_d3d12_tev.hpp`: `TevShaders` (prelude `UC_TEV(0..66)`, compilazione `fragmentMain ps_5_0` con D3DCompile, cache in memoria).
- `include/gx_d3d12_shaders_data.hpp`: blob DXBC/DXIL + `kSmokeSpecHlsl` generati dagli script in `tools/gx_shaders/`.
- `include/gx_d3d12_renderer.hpp`: `D3D12Renderer` (backend D3D12, PSO uber + specializzati TEV, blit nativo + blit esteso, copie EFB, `capture`).
- `include/gx_d3d12_bridge.hpp`: `GxD3d12Bridge` implementa `RawGxSink` (`OnRawBp`/`OnRawXf`/`OnRawDraw`/`OnRawEFBCopy`) e alimenta D3D12 renderer con gli hook raw di `GXCommandProcessor` (nessun percorso `GxHwTri` trasformato). Agganciato in `src/runtime/native_main.cpp` (`g_Memory.gx.SetRawSink(g_GxD3d12Bridge.get())`).
- Adattamenti rispetto all'originale (documentati nei sorgenti): canali copy estesi (`TextureChannels`: rgba, alpha_intensity, rgb565, r4, r8, ra4, ra8, rgb5a3, g8, b8, rg8, gb8), flag copy (`kCopyFlagIntensity=1`, `kCopyFlagAlpha=2`, `kCopyFlagEfb=4`), blit esteso compilato a runtime con D3DCompile (VS+PS `vs_5_0`/`ps_5_0`), descrittore 9 `Mode::none` non lancia, `encoded_draw_size` tollera descrittori POS/color0 omessi (colore default bianco come hardware GX).

## Fix lifter `bctrl`/`bcctrl` (crash `pc=0x20000000`) e rigenerazione
- Sintomo: dopo la schermata di caricamento carriera il run moriva con branch indiretto a `0x20000000` e leak di `r1` (stack) di `0x10` byte.
- Causa radice: in `include/ppc_lifter.hpp` (`LiftInstruction`, xo==528, forma `bctrl`/`bcctrl` con `lk=1`) il lifter generava `switch (target)` su tutte le `internalLabels` con `goto loc_<label>`. La `bctrl` di `Func_0x80194CC0` verso il thunk vtable `0x80194D78` eseguiva `goto loc_0x80194d78`, che faceva tail-call di `Func_0x801A8784(ctx); return;` senza eseguire l'epilogo di `94CC0`: `r1` restava alterato di `0x10` e il ritorno successivo saltava a `0x20000000`.
- Fix: per `lk=1` il lifter emette dispatch diretto senza `switch`:
  `{ ctx->lr = pc+4; uint32_t target = ctx->ctr & ~3u; g_Memory.DispatchIndirectBranch(ctx, target); [if (g_Memory.ShouldUnwindRfi(ctx)) return;] }`.
  `bctr`/`bcctr` (`lk=0`) mantengono il fast-path `switch (target)` su `internalLabels`.
- Test di regressione: `tests/test_lifter_diagnostics.cpp` (controlli su `bctrl`/`bcctrl` e sul percorso `bctr`).
- Rigenerazione: `cmake --build build --config Release --target make-wii-great-again` → `.\build\Release\make-wii-great-again.exe <nfs_analysis>\main.dol --split auto` (output di default `<stem>.cpp` nella cwd) → `cmake --build build --config Release --target Game_Native`. Prodotte 86 TU `<stem>_N.cpp` + `<stem>_shared.hpp` + `<stem>.cpp` (output non tracciato); verifica: 0 `[T]`, 14206 `switch (target)` (solo percorso `bctr`).

## Fix shader riproducibili (`tools/gx_shaders/`)
Fonti: `upstream D3D12 renderer reference\renderer\shaders\{smoke,tev,gbuffer}.slang`; patch applicate con `git apply` su copia temporanea; slangc 1.4.363.0 (`C:\VulkanSDK\1.4.363.0\Bin\slangc.exe`).

1. **VS smoke — selezione texcoord statica** (`smoke_static_texcoord.patch`, 2076 B, sha256 `e5bd6bcd29a81a0008f9ce70f1947837bf70644f9b01c9e01854b95441582fec`)
   - Bug driver AMD (RX 6600, 32.0.21045.35002): la lettura dinamica `input.texcoords[source - 5]` viene abbassata a `dcl_indexrange v3.xy 8` + `v[r+3]` e legge il registro sbagliato → 3D piatto/a blocchi nello showroom.
   - Fix: funzione `texcoordSource(Input, uint source)` con `switch` su indici costanti 5..12; `generateTexcoord` la usa al posto dell'indicizzazione dinamica.
   - Comandi originali (`embed_smoke_vs.py`):
     - `slangc renderer/shaders/smoke.slang -DUC_DIRECTX -DUBER -entry vertexMain -stage vertex -target dxbc -profile sm_5_0 -o smoke.dx11.vert.cso`
     - `slangc renderer/shaders/smoke.slang -DUC_DIRECTX -DUBER -entry vertexMain -stage vertex -target dxil -profile sm_6_0 -o smoke.dx12.vert.cso`
   - Output attesi (verificati `--check`): `kSmokeDx11VertHex` 27380 B sha256 `f9cb4a87ccecdb04a9306fbcca2766638f22ad7a44b16f1a855f7d53f580aeb1`; `kSmokeDx12VertHex` 24804 B sha256 `2c51a60cc9a1a23867eb1db9b94209bef4ce703ce90ee0c1c5b07797e307e553`.
2. **PS TEV — coordinate indirette anche a sampling disabilitato** (`tev_indirect_disabled_stage.patch`, 1442 B, sha256 `a2088455600f81453bca9046a4ad70aaae76adde61999a99e573d1811c6650c5`)
   - Causa radice del teal/ciano con R=0: in `tev.slang` la trasformazione indiretta (e `previousCoord` per gli stage successivi) era dentro `if ((order & 64) != 0)` (bit di abilitazione texture). Il GX hardware esegue la trasformazione indiretta su ogni stage; solo il campionamento dipende dal bit texture.
   - Fix: `coord`/`indirectCoord`/fold calcolati sempre; `tex = sampleImage(...)` resta dentro `if (order & 64)`. Verificato: R=0 non mostra piu' teal/ciano.
   - Comandi originali (`embed_smoke_ps.py`):
     - `slangc renderer/shaders/smoke.slang -DUC_DIRECTX -DUBER -DUC_SPEC -entry fragmentMain -stage fragment -target hlsl -profile sm_5_0 -o smoke.spec.hlsl`
     - `slangc renderer/shaders/smoke.slang -DUC_DIRECTX -DUBER -entry fragmentMain -stage fragment -target dxil -profile sm_6_0 -o smoke.dx12.frag.cso`
     - `slangc renderer/shaders/smoke.slang -DUC_DIRECTX -DUBER -DUC_LOGIC -entry fragmentMain -stage fragment -target dxil -profile sm_6_0 -o smoke.logic.dx12.frag.cso`
   - Output attesi (verificati `--check`): `kSmokeSpecHlsl` 50527 B sha256 `e84548e0743fce20c3c48b4d19ea93c41865263747f058169ecb5490e73254e1` (due letterali raw 40000+10527, newline LF); `kSmokeDx12FragHex` 187496 B sha256 `da03e2fb1f59b6a01b388d10afc40b8a5b9145ffda10501b02732c2601ae1f03`; `kSmokeLogicDx12FragHex` 187640 B sha256 `744c4e350744d2d4405e7133202bcab26ded22faeb85e862cf73ccf5ea35d83f`.
   - `include/gx_d3d12_shaders_data.hpp` (1002918 B, sha256 `77665d613f993fc6c32d72fce7c5d2615ebd777a711e6a6c832be9d6503f4980`).
   - Rigenerazione/verifica: `python tools/gx_shaders/embed_smoke_vs.py [--check] --slangc <slangc>` e `python tools/gx_shaders/embed_smoke_ps.py [--check] --slangc <slangc>` (senza `--check` riscrivono l'header; l'header e' gia' allineato).
   - Nota D3DCompile: la PS specializzata e' compilata a runtime da `kSmokeSpecHlsl` via D3DCompile (fxc) perche' i blob Slang DXIL non sono combinabili con VS DXBC in un PSO; `TevShaders::prelude(words)` inietta `static const uint uc_tev[67]={...}; #define UC_TEV(i) uc_tev[i]`.
3. **Copia EFB — formato pixel BP 0x43 (port bug)** (in `gx_d3d12_renderer.hpp` blit esteso + `gx_d3d12_bridge.hpp` `submitCopy`)
   - Causa del fringe verde sul paraurti (LUT applicata su alpha sbagliata): la copia EFB ignorava il pixel format di `BP 0x43` (`0=RGB8_Z24`, `1=RGBA6_Z24`), come in Dolphin `TextureConversionShader.cpp`: RGB8_Z24 forza alpha=1, RGBA6_Z24 quantizza tutti i canali a 6 bit con `(v & 0xFC) | (v >> 6)`.
   - Fix: il bridge imposta `kCopyFlagEfb` e, se `(bp_[0x43] & 7) == 1`, anche `kCopyFlagAlpha`; la PS del blit esteso applica quantizzazione RGBA6 o alpha=255 e poi la conversione canale; `blit()` usa il percorso esteso quando `channels > 2 || (channels != 2 && (flags & kCopyFlagEfb))`; i mip delle copie estese sono copie RGBA piene (`mip_channels = channels > 2 ? 0 : channels`, flags 0). Estensione Make Wii Great Again oltre D3D12 renderer (che emetteva solo rgba/alpha_intensity/rgb565).
   - Verifica run `run_fix3`: BL raw alpha-0 → pixel verdi da LUT 1444→0, verdi forti post-LUT 373→0, nuovi verdastri 0; log copie canali `0:25118, 4:11755, 7:2697, 2:1084`. Verifica automatica: `gx_d3d12_renderer` scenari 1..6 (sotto).
   - La PS del blit esteso e' in `D3D12Renderer::initialize` (HLSL inline `native_blit_extended.hlsl`, VS+PS compilati con D3DCompile).

## Test (`tests/test_gx_d3d12_renderer.cpp`, registrato in CMake come `gx_d3d12_renderer`)
Target in `if(WIN32)` di `CMakeLists.txt`: link `d3d12 dxgi d3dcompiler user32`, `add_test(NAME gx_d3d12_renderer ...)`, `SKIP_RETURN_CODE 77`; aggiunto a `MakeWiiGreatAgain_Tests`.
- Parte 1: `testTextures()` (formati, palette, CMPR, errori), `testTransforms()` (proiezione, matrici, palette, `gpu_vertex`, `mesh_vertex`, viewport).
- Parte 2: `testDecodeVertices()` (diretti/indicizzati index8/index16, attributi 9..20, errori `array_bounds`/`truncated`), `testIndicesAndCopyScale()`, `testShaderData()` (hex blob `44584243`, lunghezze, `kSmokeSpecHlsl` 50527 B con `UC_TEV(`, senza `dcl_indexrange`/`v[`, prelude esatto, `TevShaders` blocking compila variante 0 con cache hit).
- Parte 3: `testBridgeHooks()` (hook diretti con renderer non inizializzato: draw, primitiva non supportata, troncato, alias quad, errori copia EFB/depth, maschera `BP 0xFE`).
- Parte 4: `testFifoRawSink()` (`GXCommandProcessor.PushData` → `RawGxSink`: CP/XF/BP, draw claimDraw true/false, copia XFB `BP 0x4B`/`0x52`).
- Parte 5 (hardware D3D12, finestra nascosta 128x72, `initialize(..., 0.5, 16/9)`, EFB 640x480, `UC_DX_SPEC_SYNC=1`): 6 scenari `testGpuCopies()` con 4 pacchetti ciascuno (clear, copia EFB → texture GPU-only, reset nero, quad fullscreen TEV pass-through che campiona la copia) e `capture(serial, true)` ±1 su centro (320,240) e (100,100):
  1. RGBA RGB8_Z24 alpha 0 → (78,200,100,255)
  2. RGBA RGBA6 {78,200,100,130} → (77,203,101,130)
  3. alpha_intensity RGBA6 → (130,130,130,130)
  4. r8 RGB8_Z24 → (78,78,78,78)
  5. r8 + intensità RGB8_Z24 → (146,146,146,146)
  6. rgb5a3 RGBA6 → (68,204,102,146)
  - `presentations == 0` verificato; senza device D3D12 il test esce 77 (skip).
- Correzioni ai test durante la prima esecuzione (bug dei test, non del codice): macro `CHECK` convirgole in temporanei `std::array` (parentesizzati), `near`→`approx` (macro `near` di windows.h), stream index16 vertice 1 `{5,1}`, `texture_maps[6]` per la mappa 7 (mask `2<<6`).

## Note visive e confronto
- Parità con riferimento reale Wii su menu/showroom/titolo; il fringe verde sul paraurti e il teal/ciano con R=0 sono risolti e verificati. Lo showroom 3D e' corretto dopo il fix texcoord statico.
- Il testo "MISSING S..." in alto a destra sullo sfondo del menu compare sia nelle schermate vecchie sia nelle nuove: preesistente/lato gioco, non indagato.
- Dialogo/fade: osservati qualitativamente; **manca un frame di riferimento reale Wii del dialogo** per un confronto numerico.
- Backend CPU (software): tempi diversi da D3D12 renderer (~44 present/s) e non rende la scena 3D completa (spinner/titolo/avviso); screenshot a stesso secondaggio possono mostrare schermate diverse, verificare la schermata prima di confrontare i frame 1:1.
- Video attract (raggiunto senza input dopo ~30 s su "Premi A per continuare"): frame suddivisi in blocchi verticali larghi 32 px GX (4 sotto-colonne da 8 px, ciascuna traslata ~1 riga) con scanline orizzontali; nessun errore loggato (`drawErr=0`, `copyErr=0`, `palErr=0`); `texDecodes` ~44/s durante la riproduzione, `texEvict` 520→2026. Sospetto problema di formato/pitch/encode texture nel movie player; non indagato, non blocca il percorso carriera.
- Input script (`WII_INPUT_SCRIPT`): una maschera esadecimale per riga, SENZA prefisso `0x` (una riga con `x` viene scartata); una maschera per riga; lo script avanza di una riga per cambio `xfbSeq` (`SetXfbAddress`, chiamato su GX CopyDisp, `VIDEO_SetNextFramebuffer` e ogni scrittura VI TFBL). Il ritmo varia molto tra run (~16 righe/s vs ~110 righe/s sulle stesse schermate), quindi indici di riga fissi NON sono deterministici in tempo reale: usare pattern ripetuti lunghi. Tenere premuto Down ~30 righe fa scattare l'auto-repeat della tastiera del gioco (caratteri alias non deterministici). Bit maschera: 0=A, 1=B, 2=1, 3=2, 4=Plus, 5=Minus, 6=Home, 7=DUp, 8=DDown, 9=DLeft, 10=DRight, 11=C, 12=Z, 13=ZL, 14=ZR, 15=X, 16=Y, 17=L, 18=R.
- Input adattivo senza script: la finestra (`WiiNativeGameWindow`) resta nascosta; `PostMessage(WM_KEYDOWN/WM_KEYUP)` popola `g_Input.msgKeys` (percorso `keyDown` senza bisogno di focus) e logga `[INPUT] keydown vk=...`. Mappatura: VK_RETURN/VK_SPACE/'K'=A, VK_BACK/'L'/'B'=B, 'P'/'M'/VK_F1=Plus, VK_TAB=Minus, VK_ESCAPE/'H'=Home, frecce=D-pad. Helper scratch: `tools/scratch/si_drive.py` (`tap`, `taps`, `waitshot`, `sheet`). Con input reale il gioco va a tempo reale; screenshot periodici ogni 5 s (`frame_<sec>.bmp`).
- Tastiera nome ("INSERISCI NOME"): titolo, campo NOME, griglia A-M / N-Z / 1-0 / "① Cancella" / "⊕ Fine"; footer "Accetta A / Indietro B"; cursore iniziale su 'A', icona 1 = Cancella, icona Plus (`⊕`) = Fine.
- Limiti noti / gap residui:
  - quantizzazione (e dither) RGBA6 in uscita dai draw: l'EFB D3D12 e' RGBA8 UNORM, la quantizzazione avviene solo nelle copie EFB, non sul write dei draw;
  - RGB565_Z16 / sorgente RGB565 nelle copie: ordine di quantizzazione da verificare;
  - copia depth (`BP 0x43 & 7 == 3`): log `depth EFB copy conversion pending`, non implementata;
  - shortcut: texture copiate EFB non invalidate su overwrite della RAM guest; array NBT3 (`normal_index3`) disabilitato in attesa di evidenza DOL/risorse;
  - `expectedCopyFormat` rifiuta view mismatch; `checkTexgen` rifiuta texgen non standard; il mutex del bridge resta tenuto durante render/present sincrono; XFB dump raw non disponibile in modalità D3D12 renderer (`WII_XFB_DUMP` ignorato).

## Sessione 2026-12-29: DSP/AX HLE e gameplay raggiunto (si14..si19)

### Sintomo e causa radice (blocco post-difficolta')
- Run adattive `run_si12`..`si17`: menu -> CARRIERA -> INIZIA CARRIERA -> dialog alias -> difficolta' -> schermo nero -> blocco `SOSPETTO BLOCCO [post_diff]` (~60 s senza cambio stats, exit 0).
- `run_si17`: thread principale in `0x804B5434` (dentro `0x804B53FC` cancel audio, `OSSleepThread`) <- `0x804B36C4` <- `0x8047DA34`; tutti i thread in sleep; `dspCsr=0x0910`, `outMails=0`, `aiDma` fermo, `bootSync=2 initTok=1 axResume=76115`.
- Protocollo AX ricostruito da guest (`0x804E5514` handler DSP, `0x804B53FC` cancel, `0x804E5AEC` boot writer) e riferimento Dolphin (`AX.cpp`): a fine cmdlist il DSP reale invia `DSP_YIELD 0xDCD10002`; il cancel del guest mette `node+8 |= 2` e aspetta un token INIT/RESUME/YIELD che l'handler converte in `DSP_DONE 0xDCD10003` e sveglia il thread. La vecchia HLE consumava subito un `DSP_RESUME` dopo ogni cmdlist lasciando il DSP sempre idle: il cancel non trovava piu' alcun token in volo e dormiva per sempre.
- Dopo il reset (`MAIL_RESET 0xCDD10002`) il gioco fa re-init audio (`0x804B3654` -> `0x804B5204` -> `0x804B5304` -> `0x804B5114` -> `0x804E5358` -> `0x804E5AEC`) che attende il boot sync `0x8071FEED` dal ROM DSP.

### Fix (`include/wii_runtime.hpp`)
- Estratta `ServiceDspMailbox(nowTb)` (chiamata da `CheckPendingInterrupts`); la pompa mailbox/DMA AI ora include il token YIELD.
- Cmdlist AX processata: niente piu' `dspResumeArmed`; pianifica `dspAxYieldPending` a `now + 1875` tick TB (2500 cicli DSP @81 MHz) oppure `now + aiDmaPeriodTb + 500` se AI DMA armato; a scadenza push `0xDCD10002` + bit CSR `0x0080` (stesso handshake IRQ DSP/ack del guest). Gate AI DMA esteso a `dspAxYieldPending`.
- Mail CPU->DSP (`0xCDD1xxxx`): `MAIL_RESUME 0xCDD10000` -> arma `DSP_RESUME 0xDCD10001` (+1500 tick TB); `MAIL_NEW_UCODE 0xCDD10001` -> reset stato task (i successivi `0x80F3A001..D001`+vettore ri-bootano il task); `MAIL_RESET 0xCDD10002` -> reset stato task + `dspIromBootPending=true`/`TryPushDspBootSync()` (rimanda `0x8071FEED` per la re-init); `MAIL_CONTINUE 0xCDD10003` -> no-op.
- Rimosso l'arm di `dspResumeArmed` su CSR `piInt` (`0xCC00500A` bit 1), che gli cmdlist sostituiscono.
- Reset `0x80F3A001` e `ResetDspOperationalState` azzerano anche `dspAxYieldPending`/`dspAxYieldReadyTb`/`dspAxYieldTokenCount` (quest'ultimo solo con `clearCounters`).

### Test
- `tests/test_audio_ax.cpp`: aggiunto `TestAxMailProtocol` (CONTINUE no-op; boot params -> `DSP_INIT 0xDCD10000`; BABE+addr -> `DSP_YIELD 0xDCD10002` ritardato e non `DSP_RESUME`; `MAIL_RESUME` -> `DSP_RESUME 0xDCD10001`; `MAIL_NEW_UCODE` + boot -> secondo INIT; `MAIL_RESET` -> boot sync `0x8071FEED`; con AI DMA armato il gate trattiene AIDINT finche' lo YIELD non viene consumato).
- `ctest --test-dir build -C Release -E "rel_loader|codegen_split"`: 16/16 passati (incluso `audio_ax`, `gx_d3d12_renderer`).

### Verifica run `run_si19` (adaptiva, `WII_DIAG_STATE=1`, D3D12, `UC_DX_SPEC_SYNC=1`)
- Nessun `SOSPETTO BLOCCO`: menu 96 s -> carriera 102 s -> difficolta' 108 s -> nero 114 s -> intro gara 132-156 s -> HUD gara/polizia 174 s -> inseguimento 198 s; driver `race_hold_done` a 208 s, exit 0.
- `[DSPSTAT]` finale: `bootSync=3 initTok=2 axResume=0 (contatore ripartito) asndCmd=0 replyDeliv=0 csr=0x00000910 outMails=0 aiDma=45694 aiSamples=8773248 aiNz=6598433 aiPeak=32768 aiRms=3832.955624` -> re-init audio completata (bootSync 3, init token 2), audio AI non silenzioso.
- `[d3d12] stats`: `draws=13961725 verts=85298060 skipped=0 drawErr=0 copyErr=1480 palErr=0 presents=4280 copies=76374 texDecodes=1720 validation=0`; nessun `[WARN]/[ERROR]` nel log. Screenshot `frame_156/174/198.bmp` mostrano gara reale 3D con auto, HUD velocita'/minimappa, avviso "Fuggi dalla polizia!" e inseguimento.
- Nota: il driver adattivo non invia input in gara; l'auto avanza da sola fino a schiantarsi (velocita' 60 -> 4 km/h, timer 0.00 -> 9.19 in ~24 s reali, gioco piu' lento del tempo reale su host).

### Aperto / da fare
- `copyErr=1480` durante la gara: `[d3d12] EFB copy error: Invalid DirectX EFB copy rectangle` (valid_region renderer richiede x<640,y<480,w<=640-x,h<=480-y). Le copie vengono scartate senza impatto visivo evidente sugli screenshot; da indagare se sono rettangoli oltre 640x480/zero o mismatch EFB.
- `src/runtime/native_main.cpp` contiene ancora l'instrumentazione temporanea `WII_DIAG_STATE` (`[DIAGSTATE]`/`[THREAD]`/`[STACK]`/`[ALARM]`/`[DSPSTAT]`): rimuovere prima della consegna finale.
- Input in gara non ancora pilotato dal driver (acceleratore/sterzo/freni), completamento gara, salvataggio/caricamento e parita' visiva 1:1 vs Dolphin restano da verificare.

## Sessione 2026-12-29 (seguito): gameplay, blow-up fisica, frame pacing (si20..si35)

### Percorso raggiunto
- `run_si20`..`run_si33`: creazione alias (tastiera) -> CARRIERA -> difficolta' -> salvataggio NAND -> caricamento -> gara reale con HUD, polizia, collisione, Arrestato, MISSIONE FALLITA. Il salvataggio scrive `nand/title/00010000/52583959/data/ANFS U` (868352 B) e `banner.bin` (29344 B) via IPC `/dev/fs`.
- Il driver adattivo `tools/scratch/si_adaptive.py` guida il gioco; classificazione schermate con guard `race_hud` (`mean >= 15.0`) per evitare falsi positivi sui frame neri.

### Blow-up fisica in gara (causa confermata)
- Sintomo: dopo pochi secondi di gara 3D sparisce (schermo nero/HUD soltanto), velocita' ~1850-1870 km/h, proiezione NaN.
- Causa radice: il gioco clampa il dt di frame a ~64 ms; a 13-15 fps host il frame dura 67-77 ms -> dt guest = 64 ms (4x il frame Wii da 16.7 ms) -> integrazione fisica esplode. Non e' un bug di emulazione CPU/GPU: gli stessi input a dt corretto restano stabili.
- Evidenza decisiva `run_si32` (scala fissa 0.25, `time_scale.cfg`): gara visibile fino a collisione -> Arrestato -> MISSIONE FALLITA, `skipped=0`, timer a ~0.24x tempo reale, 30 present/2 s (15 fps), exit pulito.
- `si33` (scala 0.5) invalido: il blow-up avveniva a scala 1.0 prima che il driver scrivesse il file. `si32` prova il budget 1/60; 1/30 resta non testato.

### Frame pacing adattivo (implementato, design superato il 2026-12-30: vedi sotto)
- `include/wii_types.hpp`: `g_WiiTimeScale` atomico sempre attivo; `GetTimeBaseTicks()` integra il tempo reale per la scala corrente (nessun ifdef). Time Base, timer, DMA AI e scadenze guest seguono la scala.
- `include/frame_pacing.hpp` (nuovo): `kGuestFrameBudgetSec = 1/60`, `kMinTimeScale = 0.05`, `PacingScaleForWork(workSec)` (lavoro <= budget/NaN/negativo -> 1.0; altrimenti clamp(budget/work, 0.05, 1.0)); `FramePacer::OnPresent()` misura il tempo CPU del thread di gioco via `QueryThreadCycleTime` con calibrazione QPC (~5 ms spin) una tantum. Esclude le attese, quindi i menu (60 fps) restano a scala 1.0; intro/gara (60-69 ms/present) scendono a ~0.24-0.28.
- `include/gx_d3d12_bridge.hpp`: membro `FramePacer pacer_`; `submitCopy()` chiama `pacer_.OnPresent()` solo sui present riusciti (dopo render). La scala viene scritta in `g_WiiTimeScale`.
- `include/audio_xaudio2.hpp`: `StreamSamples()` imposta `SetFrequencyRatio` della source voice a `clamp(g_WiiTimeScale, 0.05, 1.0)` con isteresi 0.03 (`lastFreqRatio`), cosi' la riproduzione a `s*48 kHz` segue la produzione DMA AI a scala `s`. Verifica uditiva live non ancora fatta.
- Test: `testFramePacing()` in `tests/test_gx_d3d12_renderer.cpp` (9 casi `PacingScaleForWork` + `FramePacer` a lavoro minimo -> scala 1). `gx_d3d12_renderer`: 274 CPU/bridge/FIFO + 38 GPU = 312 controlli; `ctest` 16/16.
- Pulizia strumentazione temporanea: rimossi `WII_DIAG_STATE`/`[DIAGSTATE]`/`[THREAD]`/`[STACK]`/`[QUEUE]`/`[ALARM]`/`[DSPSTAT]`, polling `time_scale.cfg`, `WII_TIME_SCALE_DIAG` e tutte le misure TEMP-PROF (`br`/`sub`, `usBp`/`usLayout`/`accum_*`/`render_calls`/`draws_submitted`/`ProfScopeR`). Restano telemetria preesistente `prof gxcyc...`, contatori DMA AI, riga base `[d3d12] stats`, log `[DIAG]`/`[OK]`/`[DSP]`, `UC_DX_SPEC_SYNC`.

### Salvataggio intermittente (flaky, causa ignota)
- `si34`: bloccato sulla seconda schermata "Salvataggio. Non toccare..." (t=114..220); NAND completo (ANFS U 868352 B + banner.bin), IPC log 84 righe come si32, present ~20 fps, tap A ricevuti; nessun WARN/ERROR. Ucciso manualmente.
- `si34b` (scala 0.5): bloccato sulla prima schermata di salvataggio fino a `SI_MAX_SECONDS=800`; ANFS U troncato a 851968 B (52x16384, manca l'ultimo blocco), niente banner.bin; IPC log 82 righe, ultima open ANFS U senza riapertura/banner.bin; present ~20 fps, A ricevuti.
- `si31`/`si32`/`si33` passano il salvataggio: il blocco non e' deterministico. Sospetto thread/fiber guest o race di timing nel salvataggio; non indagato oltre (servirebbe re-instrumentare lo stato thread).

### Verifica in corso
- `si35` (avvio automatico, `SI_RACE_HOLD=120 SI_MAX_SECONDS=800`, `SI_RACE_SCALE` non impostato, nuovo `Game_Native` con pacing adattivo): esito da registrare. Se il salvataggio passa e la gara resta visibile fino a MISSIONE FALLITA con `skipped=0` e exit 0, il pacing adattivo e' verificato a budget 1/60.

### Limiti noti aggiuntivi
- Salvataggio intermittente (vedi sopra).
- Pacing adattivo: verifica live in corso; scala 0.5/1/30 non testata; `SetFrequencyRatio` non verificato all'ascolto.
- `copyErr=1480` (rettangoli copia EFB fuori valid_region durante la gara) ancora da indagare; copia depth EFB non implementata; parita' visiva 1:1 vs Dolphin non ancora fatta su tutte le schermate.

## Sessione 2026-12-30: Loop B fast-forward, pacing ridisegnato, pulizia (run_adap1)

### Loop B (spin iniziale, ~650M istruzioni interpretate)
- Causa: non e' un deadlock, e' un'attesa timeout retail. Body `0x801701BC`: `lwz/addi/stw` contatore `r1+8` fino a max `-0x74c8(r13)` (`0x3000000`), polling flag `-0x30ef(r13)` via leaf `0x80170150` (`lbz r3; blr`), check `0x80170238` (`bl; rlwinm.; beq body`).
- Fix (`include/wii_runtime.hpp`): `PollTimeoutLoop::Match` + fast-forward nel DIB quando `pc==bodyPc`: salta a `max-1` a blocchi di 65536 iterazioni scrivendo il contatore in memoria per blocco, rilegge max/stop/poll, chiama `CheckPendingInterrupts` a soglia TB `>= 20250` tick, ripristina registri/LR/CR0 del ramo loop-continue; l'ultima iterazione resta all'interprete. Commento `shortcut:` documenta l'approssimazione IRQ a blocchi.
- Test: `TestPollTimeoutLoop()` in `tests/test_audio_ax.cpp` con parole DOL reali + mutazioni negative; `test_audio_ax.exe` -> `ALL AUDIO TESTS PASSED`.
- Evidenza `run_adap1`: warning di boot a t=6s (vecchio `run_diag13`: schermo nero a 12s/18s); a parita' di draw (`~101-110k`) `interp=154M` contro `984M` (~830M in meno).

### Frame pacing adattivo ridisegnato (`include/frame_pacing.hpp`)
- Il design precedente (linee 139-145) era superato: death spiral sugli stall lunghi e nessun recupero rapido.
- Nuovo: `kEngageWorkSec=2/60` (33.3 ms) deadband; `kMinTimeScale=0.05`; `PacingTargetScale(work)` = 1.0 se `work<=2T`/NaN/negativo, altrimenti `clamp(T/work, 0.05, 1.0)`; stall `work>0.25s || wall>0.25s` ignorati (mantengono la scala corrente); attacco immediato `target` se `target<=current`; rilascio `min(target, current*rate)` con rate 2.0 se `work<=T`, altrimenti 1.25. `PacingNextScale` testata anche con NaN/negativi.
- Test: `testFramePacing()` riscritto in `tests/test_gx_d3d12_renderer.cpp`; `test_gx_d3d12_renderer.exe`: CPU/bridge/FIFO 289 + totale 327; `ctest --test-dir build -C Release -E "rel_loader|codegen_split"` 16/16.
- Pulizia: rimossi i diagnostici temporanei da `include/wii_runtime.hpp` e `include/gx_fifo.hpp`; sistemati in place i `recompiled_game*.cpp` contaminati (nessun `tf_log`); `git grep` sui file tracciati trova residui solo in `tools/scratch/si_auto.py`/`si_adaptive.py` (clear env).

### Verifica live `run_adap1` (NAND fresco, `SI_RACE_HOLD=120 SI_MAX_SECONDS=800`, `--play`)
- Driver exit 0, `race_hold_done` a 643s, uscita gioco F10 exit 0. Percorso: alias -> due salvataggi passati (`frame_084/102`) -> menu -> carriera -> difficolta' -> caricamento -> cutscene -> gara 1 -> Arrestato -> MISSIONE FALLITA (`frame_378`) -> tap A -> menu -> gara 2 (hold 120s) -> F10.
- Finale: `draws=123883928 verts=709652298 skipped=0 drawErr=0 copyErr=0 palErr=0 validation=0 packets=354162 presents=14179 copies=339983 texDecodes=7640 texEvict=0 pending=2360`.
- Gara 1, timer da screenshot ogni 6s: `frame_276=0.83` -> `frame_318=12.23` = 11.40s guest / 42s wall ~ 0.27x (`frame_300=7.51`, `frame_324/330=12.53`).
- Gara 2: `frame_534=1.31` -> `frame_636=27.78` = 26.47s guest / 102s wall ~ 0.260x stabile per 120s; presents 323/20s ~ 16 fps (13:39:36-13:39:56) e 292/20s ~ 14.6 fps (13:40:37-13:40:57), coerente con 60 fps * ~0.26.
- Menu/UI: scala non loggata (diagnostica rimossa); recupero garantito da `PacingNextScale` (con `work<=T`, rate 2.0: da 0.26 a >=1 in 2 present) + test unitari; indiretto: warning boot a 60+ fps (1310 present/20s), cutscene/menu 20-29 fps, transizioni rapide. Valore esatto non misurato live.

### Aperto / limiti noti
- Salvataggio intermittente non riprodotto in `run_adap1`; causa ignota.
- `copyErr=1480` non riprodotto qui (`copyErr=0`); depth EFB copy (`BP 0x43&7==3`) non implementata; parita' visiva 1:1 vs Dolphin non fatta su tutte le schermate.
- Pacing: budget 1/60 verificato in gara (~0.26x); scala fissa 0.5 e 1/30 non testate; `SetFrequencyRatio` audio non verificato all'ascolto.
- Overlay arancione inseguimento/chevron in gara 2 (`frame_558..636`) non indagato.

## Licenza e attribuzione
- `LICENSE.reference-d3d12` (GPL-3.0) copiato in root; ogni header portato cita il commit D3D12 renderer `d5b1cc6dd7b72499a075814f61c52c39cec92f74` e il file originale.
- Make Wii Great Again non ha ancora una licenza scelta: decidere la compatibilita' (GPL-3.0) prima di distribuire.

## File utili
- Header portati: `include/gx_d3d12_types.hpp`, `include/gx_d3d12_tev.hpp`, `include/gx_d3d12_shaders_data.hpp`, `include/gx_d3d12_renderer.hpp`, `include/gx_d3d12_bridge.hpp`; RVZ: `include/rvz_reader.hpp` (integrato in `DiscImageReader`), CPU/FP: `include/ppc_fpu.hpp`.
- Shader/patch/script: `tools/gx_shaders/` (`smoke_static_texcoord.patch`, `tev_indirect_disabled_stage.patch`, `embed_smoke_vs.py`, `embed_smoke_ps.py`).
- Test: `tests/test_gx_d3d12_renderer.cpp` (registrato, `gx_d3d12_renderer`); `tests/test_rvz.cpp` (manuale, non registrato in CMake).
- Runtime/init/screenshot: `src/runtime/native_main.cpp`; GX: `include/gx_fifo.hpp`.
- Originale D3D12 renderer (riferimento pulito): `upstream D3D12 renderer reference\renderer\d3d12_renderer.cpp`, `renderer\shaders\smoke.slang`, `renderer\shaders\tev.slang`.
- `tools/scratch/`: script manuali di debug lasciati come sono (non tracciati; `input_lateA.txt` usato per le run NFS).
- Convenzione test: `Step` non azzera `*outReturned`; inizializzare `returned=false`.
- `WII_RENDER_SCALE` default 1.0 (clamp 0.5..6), aspect 16/9, output 1904x1041 a scala 1.0; EFB 1280x960.
- Il PC era stato spento con `Stop-Computer -Force` dopo il salvataggio del file precedente; i workdir temporanei delle run (`%TEMP%\opencode\frame_*`) sono stati ripuliti dal sistema, restano le metriche riportate sopra.

## Sessione 2026-12-30 (seguito): Studio allineato al root, README bilingue, release 0.5.1 hotfix

### Fix compilazione Studio Windows (commit `29cc69c`)
- Sintomo: `Ricompila in EXE` da Studio falliva su MinGW con `undefined reference to '__imp__SetupDiDestroyDeviceInfoList'` da `InputManager::StartDualSenseReader`.
- Causa: il template CMake embedded in `src/gui/main_gui.cpp` (`WriteWorkspaceCMakeLists`) linkava `d3d12 dxgi d3dcompiler ${WII_XAUDIO2} ${WII_XINPUT} bcrypt winmm` ma mancava `hid setupapi` rispetto al `CMakeLists.txt` root; inoltre `PrepareStudioWorkspace` con `.studio-ready` valido non riscriveva `CMakeLists.txt`, quindi i workspace gia' estratti restavano col template vecchio.
- Fix: aggiunti `hid setupapi` al `target_link_libraries(Game_Native ...)` del template; `PrepareStudioWorkspace` quando il commit combacia chiama comunque `WriteWorkspaceCMakeLists(ws)`. Il template Qt Linux (`main_gui_qt.cpp`) era gia' coerente e non e' stato toccato.
- Verifica: workspace test `%TEMP%\opencode\ws_link_test` con `include/*.hpp`, `src/runtime/native_main.cpp`, template estratto e stub con marcatore `file principale` + `WiiPort::g_GameContext`: `cmake --build ... --target Game_Native` linka pulito (`Release/stub.exe`, 6008915 B) con `-ld3d12 -ldxgi -ld3dcompiler -lxaudio2_8 -lxinput1_4 -lbcrypt -lwinmm -lhid -lsetupapi`. `MakeWiiGreatAgain_Studio` compila `main_gui.cpp` con MinGW; il link MinGW fallisce per `rsrc merge failure: multiple non-default manifests` (limitazione risorse MinGW preesistente; release ufficiale MSVC).
- Nota ambiente: toolchain LLVM-MinGW usata nelle sessioni precedenti non e' piu' presente; PATH attuale usa WinLibs MinGW-w64 POSIX UCRT g++ 16.2.0 + Ninja + CMake. `build/` locale ha cache stale su LLVM-MinGW: usare dir temporanea o riconfigurare.

### README bilingue (commit `ce8870f`, `2d3749e`, `5e2dd60`)
- `README.md` inglese + `README.it.md` italiano, selettore lingua, logo `assets/logo.jpeg`, badge Windows/Linux + Community Fluxer (`https://fluxer.gg/sdpwEuee`), solo Need for Speed: Undercover come titolo di riferimento; rimossi FIFA 15 e Choices.

### Release 0.5.1 hotfix (commit `b71648e`, tag `v0.5.1`)
- `src/gui/studio_version.hpp`: `kStudioVersion = "0.5.1"` (la CI rifiuta tag diversi da `v<kStudioVersion>` e accetta solo `d.d.d`; `v0.5.0` esisteva gia', quindi hotfix come nuova patch).
- `.github/release-notes/v0.5.1.md`: note hotfix (fix link `hid setupapi`, rewrite template workspace, README bilingue).
- README aggiornati a `0.5.1` nella sezione procedura di release.
- Push `main` (`29cc69c..b71648e`) + tag annotato `v0.5.1`; workflow `windows-build.yml` su tag esegue `build`, `appimage`, `release-assets` (pubblica `MakeWiiGreatAgain_Studio_Setup.exe` e `MakeWiiGreatAgain_Studio-x86_64.AppImage`).
- Non verificato: esito CI/release (nessun `gh` autenticato in locale) e smoke test reale di ricompilazione con l'installer MSVC 0.5.1.

## Sessione 2026-12-30 (fix runtime): crash bootstrap MinGW GCC 16.2 e release 0.5.2

### Diagnosi
- Sintomo: Need for Speed - Undercover ricompilato da Studio 0.5.1 con WinLibs MinGW GCC 16.2.0 crasha all'avvio (~1.1 s) con `0xC0000005` in `ntdll!RtlVirtualUnwind2` (`mov 0x8(%r9),%r8`) durante `longjmp` -> `RtlUnwind`.
- Causa: `StartRecompiledGame` generato contiene `setjmp` e un frame ~0x19E0; GCC forza il frame pointer (`UNWIND_INFO`: FrameRegister=RBP, FrameOffset=0) ma salva `xmm6/xmm7` con `SAVE_XMM128` a offset positivi 0x1980/0x1990 rispetto a RSP finale. `RtlVirtualUnwind2` usa come base RBP (~entry RSP) e legge fuori dallo stack. Riprodotto in minimale con g++ 16.2 `-O2` (`setjmp` + buffer 6000B + clobber `xmm6/xmm7` -> exit -1073741819); spostando `setjmp` in un wrapper `noinline` minimo con corpo pesante in funzione separata -> exit 0 (funziona anche con clang++ LLVM-MinGW).
- Evidenza PE/gdb: `.pdata`/`.xdata` exe Studio, `StartRecompiledGame` RVA [0x3fa880,0x3fd335) prima del fix; `bootFiberJmp` e stack dumpati in gdb; con ASLR off il crash non si manifestava per indirizzi stack diversi ma il bug unwind restava latente.

### Fix generatore (`src/recompiler/main.cpp`)
- Emette `static WII_NOINLINE void RunRecompiledBootstrapInitial()` (crt0, ripresa post-rfi, `ApplyArenaHiSdaPatches`, eventuale avvio runtime devkit) senza `setjmp`.
- Emette `static WII_NOINLINE void RunRecompiledBootstrap()` con `setjmp(g_Memory.bootFiberJmp)` -> `RunRecompiledBootstrapInitial()` / `g_Memory.RunResumedFiberLoop(&g_GameContext)`.
- `StartRecompiledGame` imposta `fiberJmpBufs[bootFiber] = &bootFiberJmp` e chiama `RunRecompiledBootstrap()`, senza `setjmp` nel frame grande.
- Test: `tests/test_codegen_split.cpp` verifica helper emessi, assenza `setjmp(` in `StartRecompiledGame` e chiamata al wrapper.

### Verifica
- Patch diretto del main cpp NFS workspace + rebuild Ninja con g++ 16.2.0: `RunRecompiledBootstrap` [0x3fae20,0x3fae6a) frameReg=RBP/offset=0, alloc 0x20, nessun salvataggio XMM; `StartRecompiledGame` frameReg=0; run `WII_EXIT_MS=8000` exit 0, log 48797 B con present e chiusura pulita (`[MAIN] Chiusura completata con successo.`).
- Build CLI `make-wii-great-again` + `test_codegen_split` in dir temp con g++ 16.2: build OK, `ALL CODEGEN SPLIT TESTS PASSED`.
- Rigenerazione NFS con `make-wii-great-again.exe <rvz> <out.cpp> --split 8`: 86 TU, 1.1 s, exit 0; sezione bootstrap generata identica byte-per-byte al patch testato.
- Non verificato: compilazione MSVC/CI della release 0.5.2 e run exe installato da installer.

### Release 0.5.2 (commit `93102c1`, tag `v0.5.2`)
- `src/gui/studio_version.hpp`: `kStudioVersion = "0.5.2"`; `.github/release-notes/v0.5.2.md`; README aggiornati a `0.5.2` nella procedura di release.
- Push `main` (`f65fa50..93102c1`) + tag annotato `v0.5.2` (spostato sul commit rebasato dopo `f65fa50 docs: rimuovi CONTESTO.md`; `CONTESTO.md` non ricreato).

### Prossimo passo
- Controllare run GitHub Actions del tag `v0.5.2` e presenza asset in Releases (`MakeWiiGreatAgain_Studio_Setup.exe`, `MakeWiiGreatAgain_Studio-x86_64.AppImage`); provare `Ricompila in EXE` con Studio 0.5.2 e MinGW su NFS.

## Sessione 2026-12-31 (issue #16): schermo bianco cube.dol e path giochi

### Diagnosi
- `cube.dol` e' software renderer bare-metal: scrive YUYV 4:2:2 640x480 direttamente nell'XFB, nessuna attivita' GX/WGPIPE.
- `HandleMMIO_Read` non gestiva i registri VI letti da `cube.dol` (`0xCC002000`, `0xCC00206C`, fb `0xCC00201C`/`0xCC002024`): aggiunti default NTSC 480i (`viVertTiming=0x0F06`, `viClock=0`) e read/write 16/32-bit coerenti.
- Con `g_GxD3d12Active` true e nessun draw/copia GX, il main loop non presentava l'XFB raw (present solo in `OnRawEFBCopy`): `presents=0`, finestra bianca.
- Compilare `cube.dol` sovrascriveva il `game_path.txt` condiviso in root/`build/Release`, rompendo anche l'exe NFS gia' compilato.

### Fix
- `include/gx_d3d12_renderer.hpp`: nuovo `present_rgba(const gx::TexturePixels&, uint64_t serial)` (upload RGBA8, blit su output, copy backbuffer, Present).
- `include/gx_d3d12_bridge.hpp`: `presentRawXfb` (conversione `ConvertXfbToRgba` weave, serial, `stats_.rawPresents`, pacer), flag atomico `gxUsed_` impostato in `OnRawDraw`/`OnRawEFBCopy`, `gxUsed()`.
- `src/runtime/native_main.cpp`: branch D3D12 main loop presenta raw XFB solo se `!gxUsed()` e `(xfbChanged || refreshDue)`; log stats con `raw=%llu`.
- `include/wii_runtime.hpp`: sidecar `<stem>.game_path.txt` (exeDir poi CWD), `<stem>.dol`, poi legacy `game_path.txt`/`boot.dol`; default/read VI.
- GUI (`main_gui.cpp`, `main_gui_qt.cpp`): scrive `<stem>.game_path.txt` in root e `build/Release`, copia `.dol` in `build/Release/<stem>.dol` + alias `boot.dol`; commento in `src/recompiler/main.cpp`.
- Test: `tests/test_runtime_fixes.cpp` (CMake target `test_runtime_fixes`, in `MakeWiiGreatAgain_Tests`); check `gxUsed`/`presentRawXfb` in `tests/test_gx_d3d12_renderer.cpp`.

### Verifica
- `cube_ws` (copia header aggiornati + `native_main.cpp`): `cube.exe` run `WII_EXIT_MS=8000`, `EXIT=0`; log `[VI] XFB (registro VI) = 0x000B8E20`, `[LOOP] Primo frame guest presentato (D3D12 serial=1)`, stats finale `draws=0 ... presents=0 raw=424 ... | gpu presents=424 ... validation=0`; screenshot 1904x1041 nero con cubo/parallelogramma viola (non bianco).
- `test_runtime_fixes`: `ALL RUNTIME FIXES TESTS PASSED`.
- `test_studio_version`, `test_gx_d3d12`, `test_gx_d3d12_gpu`, `test_codegen_split` (con argomenti CTest): PASS/EXIT=0.
- `test_gx_d3d12_renderer`: passano i nuovi check; fallisce solo il preesistente `attr11 colore 6` (L594) anche su HEAD pulito compilato con WinLibs GCC 16.2 (verificato via `git archive HEAD`); `gx::State s;` in quel TU azzera `formats` pur con `Format` default a components=3/type=4. Non causato da queste modifiche; CI Windows usa MSVC.
- `make-wii-great-again` CLI e object `main_gui.cpp` ricompilati con WinLibs GCC 16.2 (`EXIT=0`).
- Run NFS Undercover end-to-end (`nfs_ws`, rigenerato con `make-wii-great-again.exe` attuale, 86 TU, `NeedForSpeed.exe` 234874601 B): `WII_EXIT_MS=12000`, `EXIT=0`; `LoadDol` carica dal sidecar `NeedForSpeed.game_path.txt` l'RVZ `D:\Wii\Need for Speed - Undercover (Europe) (Es,It).rvz` (`game_path.txt` assente); stats finale `draws=10458 verts=167124 ... presents=315 raw=0 copies=624 texDecodes=20 ... validation=0`, `gpu presents=315`, chiusura pulita `[MAIN] Chiusura completata con successo.`; screenshot 1904x1041 non bianco (white 2.6% campioni). Gating `gxUsed_` verificato: raw resta 0 con GX attivo.
- CI GitHub: run `Windows and Linux build` su `main` (8f5cfbc) e tag `v0.5.3` completed/success (job build, appimage, tests; `release-assets` success sul tag); release `v0.5.3` pubblicata con `MakeWiiGreatAgain_Studio_Setup.exe` (3166936 B) e `MakeWiiGreatAgain_Studio-x86_64.AppImage` (36940280 B). Issue #16 chiusa automaticamente dal commit `Fixes #16`.

### Release 0.5.3
- `src/gui/studio_version.hpp` `0.5.3`; `.github/release-notes/v0.5.3.md`; README EN/IT aggiornati (sidecar path, versione).
- Commit con `Fixes #16`, push `main`, tag `v0.5.3`, commento/verifica issue e CI via API GitHub.

## Sessione 2026-12-31 (issue #17): output Studio solo percentuale e Copia log su errore

### Modifiche
- `src/gui/build_log.hpp`: `BuildProgressFraction` + `ParseProgressFraction` (max 1.000.000, `total > 0`).
- `tests/test_build_log.cpp`: check `[12/86]`, `[LIFTER] 256/1024` e casi invalidi (return 41-43) in entrambi i rami Win32/Linux.
- `src/gui/main_gui.cpp`: rimossi filtro/scroll/clear/Pulisci output e rendering del log; area Output con barra proporzionale, percentuale grande (`0%..100%`, rossa in errore), tasto `Copia log` owner-draw in stile Studio visibile solo su errore/build fallita (`Ctrl+C` e menu contestuale). Log completo in `g_LogLines` e su disco. Progresso da checkpoint pipeline + `[PHASE n/5]`, `[LIFTER] n/total`, `[n/m]` build, creep ogni 2 s, monotono.
- `src/gui/main_gui_qt.cpp`: parita' Qt (`QLabel` percentuale, `QProgressBar` determinata 0..100, `Copia log` nascosto fino a errore, log completo in `lines_`, stessi checkpoint/parse).
- README EN/IT e `.github/release-notes/v0.5.3.md` aggiornati.

### Verifica
- `test_build_log` exit 0; `test_runtime_fixes` exit 0 (nessuna regressione #16); `test_studio_version` exit 0.
- object `src/gui/main_gui.cpp` compilato con WinLibs GCC 16.2 exit 0; link locale `MakeWiiGreatAgain_Studio` fallisce solo per il preesistente `rsrc merge failure: multiple non-default manifests`.
- CI GitHub `Windows and Linux build` su `main` e tag `v0.5.3` (commit `6f7e6a4`): success (job build, appimage, tests, release-assets).
- Release `v0.5.3` (id `504703162`) sovrascritta: `MakeWiiGreatAgain_Studio_Setup.exe` 3166246 B sha256 `d91455b6f7f16a1751457d7c5ede8b635adaedfc0d740a54fd256fd797db2938`; `MakeWiiGreatAgain_Studio-x86_64.AppImage` 36940280 B sha256 `c55cb34ddef5274cb18958f1ee835ffb2469b890401421c0ba5bd21c1c62d4f0`.

### Non verificato / prossimo passo
- GUI Qt Linux non eseguita localmente (Qt6 non disponibile): verificata solo in CI (build+test).
- Provare Studio Windows 0.5.3: percentuale durante `Ricompila in EXE`, `Copia log` assente senza errori e presente dopo errore/build fallita.

## Sessione 2026-12-31 (issue #18): cache persistente istruzioni + write-if-changed

### Modifiche
- `include/lift_cache.hpp` (nuovo): `InstructionLiftCache` journal binario per-DOL in `.liftcache/<globalHash>.lc`, una entry per istruzione (SHA-256 via BCrypt/OpenSSL), delta diagnostici per entry, move-out delle stringhe in hit, riparazione journal troncato/magic sconosciuto, statistiche hit/miss.
- `include/ppc_lifter.hpp`: `EnableInstructionCache(dir)` con fingerprint globale (sezioni DOL, entry/BSS, setjmp/longjmp, funzioni scoperte, rfiCallers, simboli); chiave istruzione = SHA256(globalHash + pc + parola); in `LiftFunction` lookup/store per ogni istruzione con ricostruzione diagnostica via `BuildLiftDiagDelta`/`ApplyLiftDiagDelta`.
- `src/recompiler/main.cpp`: abilita la cache prima del lift (disattivabile con `WII_NO_LIFT_CACHE=1`), log `[CACHE]`; `WriteFileIfChanged` per main/parti/header; il cleanup stale non cancella piu' header/parti dell'attuale split (li lascia a WriteFileIfChanged), rimuove solo file fuori dallo split corrente o di input precedenti (marker).
- `tests/test_lift_cache.cpp` (nuovo) + CMake target `lift_cache` (linka bcrypt/OpenSSL) e aggiunta a `MakeWiiGreatAgain_Tests`; `test_lifter_diagnostics` ora linka crypto (il lifter referenzia SHA).
- `.gitignore`: `.liftcache/`.

### Verifica (WinLibs GCC 16.2, build temp `mwga-build`)
- `test_lift_cache` exit 0 (miss prima run, hit seconda, corpi/diagnostica identici, DOL modificato -> miss, journal corrotto -> riparazione).
- `test_lifter_diagnostics`, `test_build_log`, `test_runtime_fixes`, `test_studio_version` exit 0; `test_codegen_split` exit 0 (cleanup selettivo e split 1/2/switch invariati).
- E2E CLI su DOL sintetico 16 istruzioni: run1 `0 riutilizzate, 16 tradotte`, file `.lc` 2239 B; run2 `16 riutilizzate, 0 tradotte` e tutti i generati `invariato` con mtime/hash preservati; `WII_NO_LIFT_CACHE=1` nessuna riga `[CACHE]`.

### Non verificato / prossimo passo
- Speedup reale di una rigenerazione grande (NFS/canale) non misurato: il lifting CLI e' ~1 s su NFS, il guadagno end-to-end atteso viene dal mancato rebuild C++ delle TU invariate (mtime preservati).
- La cache e' nel workspace/root accanto all'output: i workspace Studio versioned per commit partono freddi a ogni nuova Studio; le rigenerazioni sulla stessa versione sono calde.

## Sessione 2026-12-31 (issue #19): rename totale WiiRecomp -> Make Wii Great Again

### Regole di naming
- Brand visuale: `Make Wii Great Again`; app: `Make Wii Great Again Studio`.
- Identificatori/file/asset: Pascal `MakeWiiGreatAgain` (es. `MakeWiiGreatAgain_Studio.exe`, `MakeWiiGreatAgain_Studio_Setup.exe`, `MakeWiiGreatAgain_Studio-x86_64.AppImage`, target CMake `MakeWiiGreatAgain_Studio`/`MakeWiiGreatAgain_Tests`, funzione `RunMakeWiiGreatAgainRecompiler`).
- Slug CLI/repo/path: `make-wii-great-again` (target `make-wii-great-again`, repo GitHub `ValerioMassimoDeCecco/make-wii-great-again`, dir dati `Make Wii Great Again`).
- Mantenuti: namespace C++ `WiiPort`, prefissi macro/CMake `WII_*` e la parola `Wii` (piattaforma); il nome proprio della skill `wii-recomp-1to1` in `AGENTS.md` (non e' brand).

### Modifiche
- 59 file tracciati riscritti byte-level (script one-off nel temp, non committato): codice C++/Qt/Win32, CMake, workflow CI, installer Inno, script Linux/AppImage/desktop, README EN/IT, docs, note release, test, skill repo, log evidence, patch e script `tools/`.
- File rinominati con `git mv`: `installer/MakeWiiGreatAgainStudio.iss`, `installer/linux/make-wii-great-again-studio.desktop`, `docs/make_wii_great_again_recompiler_spec.md`.
- Marker generati e stringhe CMake/workflow/Qt/Win32 allineati a `Make Wii Great Again AOT Recompiler` (file principale/parte/header condiviso).
- Casi tecnici corretti a mano dopo la replace: nome asset nel JSON escape di `test_studio_version` (`MakeWiiGreatAgain\u005f...`), classe finestra `MakeWiiGreatAgainGxD3d12Test`, nome Mii `MakeWiiGA` (limite campo 10 char; nome completo nel commento) con check in `test_system_ios`.
- `assets/logo.jpeg`: wordmark sostituito con Pillow (glifo originale intatto, nuova scritta `Make Wii Great Again` con `Wii` cyan + sottotitolo); `installer/studio.ico` non contiene testo (solo glifo), invariato. Rimosso artefatto ignorato `installer/Output/WiiRecomp_Studio_Setup.exe`.
- Repo GitHub rinominato via API in `make-wii-great-again` e remote aggiornato.

### Verifica (WinLibs GCC 16.2, build temp `mwga-build`)
- `MakeWiiGreatAgain_Tests` compilato interamente; ctest: 19/20 pass, unico fail il preesistente `gx_d3d12_renderer` (`attr11 colore 6`, solo GCC locale, identico a prima del rename).
- Eseguiti verdi: `lift_cache`, `lifter_diagnostics`, `codegen_split`, `studio_version`, `ppc_compat`, `runtime_fixes`, `build_log`, `input_script`, `wiimote_feedback`, `asset_formats`, `system_ios` (dopo aggiornamento check Mii).
- Oggetto `MakeWiiGreatAgain_Studio.dir/src/gui/main_gui.cpp.obj` compilato; CLI `make-wii-great-again.exe` buildata.
- `git grep` finale per `WiiRecomp|wiirecomp|WIIRECOMP|wii-recomp|wii_recomp|Wii Universal` sui file tracciati: zero match (escluso l'untracked preesistente `tools/scratch/boot2_clean_lift/`, non toccato).

### Non verificato / prossimo passo
- GUI Qt6 Linux non compilata/eseguita localmente (Qt6 assente): verifica in CI.
- La cartella locale del repo resta `C:\Users\Valerio\Desktop\wiirecomp` (solo nome directory; il repo remoto e' rinominato); rinominarla a mano se si vuole.
- Auto-update dalla vecchia installazione 0.5.3: l'updater vecchio cerca `WiiRecomp_Studio_Setup.exe`; la release rinominata pubblica solo asset nuovi, quindi l'aggiornamento automatico dalla 0.5.3 precedente non trova l'asset: serve scaricare manualmente il nuovo installer (o pubblicare una copia dell'asset col vecchio nome, non fatto per non lasciare il brand nella release).
