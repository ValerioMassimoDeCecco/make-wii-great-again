#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <iostream>
#include <fstream>
#include <vector>
#include <memory>
#include <thread>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <exception>
#include "wii_runtime.hpp"
#include "native_renderer_d3d12.hpp"
#include "gx_d3d12_backend.hpp"
#include "gx_d3d12_bridge.hpp"
#include "audio_xaudio2.hpp"
#include "input_manager.hpp"
#include "config_manager.hpp"
#include "mod_engine.hpp"

#pragma comment(lib, "winmm.lib")

namespace WiiPort {
    NativeWiiRuntime g_Memory;
    D3D12Renderer    g_Renderer;
    GxD3d12Backend   g_GxBackend;
    XAudio2Manager   g_Audio;
    InputManager     g_Input;
    GameConfig       g_Config;
    ModEngine        g_ModEngine;
}

using namespace WiiPort;

std::atomic<bool> g_IsRunning = true;
std::atomic<ULONGLONG> g_StmPowerDeadlineMs = 0;
static gxr::D3D12Renderer g_GxD3d12Renderer;
static std::unique_ptr<GxD3d12Bridge> g_GxD3d12Bridge;
static std::atomic<bool> g_GxD3d12Active{false};
static std::atomic<uint64_t> g_GxD3d12ResizePending{0};
static std::atomic<uint64_t> g_AiDmaCount{0};
static std::atomic<uint64_t> g_AiDmaSamples{0};
static std::atomic<uint64_t> g_AiDmaNonZero{0};
static std::atomic<uint64_t> g_AiDmaPeak{0};
static std::atomic<double>   g_AiDmaSumSq{0.0};

// Prototipo della funzione di avvio del gioco ricompilato
extern int StartRecompiledGame();

// Win32 Window Procedure
LRESULT CALLBACK WindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) {
                const uint32_t w = (uint32_t)LOWORD(lParam), h = (uint32_t)HIWORD(lParam);
                Log("[WINDOW] WM_SIZE " + std::to_string(w) + "x" + std::to_string(h));
                if (g_GxD3d12Active.load(std::memory_order_relaxed)) {
                    // Il resize del renderer D3D12 avviene nel main loop, fuori dal WndProc e dal mutex del bridge.
                    g_GxD3d12ResizePending.store((uint64_t(w) << 32) | h, std::memory_order_relaxed);
                } else {
                    g_Renderer.Resize(w, h);
                }
            }
            return 0;
        case WM_ERASEBKGND:
            return 1; // Impedisce a Windows di ridipingere lo sfondo in bianco
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CLOSE:
            Log("[WINDOW] WM_CLOSE ricevuto");
            if (g_StmPowerDeadlineMs.load() == 0 && g_Memory.ios.TriggerPowerEvent()) {
                g_StmPowerDeadlineMs.store(GetTickCount64() + 2000ULL);
                Log("[STM] Pulsante POWER: evento inviato a /dev/stm/eventhook...");
                return 0;
            }
            g_IsRunning = false;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            Log("[WINDOW] WM_DESTROY: chiusura ciclo messaggi");
            g_IsRunning = false;
            PostQuitMessage(0);
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (wParam < 256) g_Input.msgKeys[wParam] = true;
            Log("[INPUT] keydown vk=" + std::to_string((int)wParam));
            if (wParam == VK_F9 && (lParam & 0x40000000LL) == 0) {
                g_Memory.ios.TriggerResetEvent(true);
                Log("[STM] Pulsante RESET (F9) inviato a /dev/stm/eventhook.");
            }
            if (wParam == VK_F10) {
                Log("[INPUT] F10: richiesta chiusura runtime");
                g_IsRunning = false;
                DestroyWindow(hwnd);
            }
            return 0;
        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (wParam < 256) g_Input.msgKeys[wParam] = false;
            if (wParam == VK_F9) g_Memory.ios.ReleaseResetButton();
            return 0;
        case WM_LBUTTONDOWN: g_Input.msgMouseL = true; return 0;
        case WM_LBUTTONUP:   g_Input.msgMouseL = false; return 0;
        case WM_RBUTTONDOWN: g_Input.msgMouseR = true; return 0;
        case WM_RBUTTONUP:   g_Input.msgMouseR = false; return 0;
        case WM_MBUTTONDOWN: g_Input.msgMouseM = true; return 0;
        case WM_MBUTTONUP:   g_Input.msgMouseM = false; return 0;
        case WM_KILLFOCUS:
            Log("[INPUT] WM_KILLFOCUS: reset stato tasti/mouse");
            for (bool& k : g_Input.msgKeys) k = false;
            g_Input.msgMouseL = g_Input.msgMouseR = g_Input.msgMouseM = false;
            return 0;
        default:
            return DefWindowProc(hwnd, uMsg, wParam, lParam);
    }
}

// Dump dell'XFB grezzo (YUYV) per confronti a monte del presenter; il .txt affiancato
// riporta le dimensioni, cosi' i tool non devono indovinarle.
static bool SaveXfbRaw(const uint8_t* xfb, const std::string& path, uint32_t width, uint32_t height) {
    if (!xfb || path.empty() || width < 2 || height == 0) return false;
    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) return false;
    out.write(reinterpret_cast<const char*>(xfb), (std::streamsize)((size_t)width * height * 2u));
    out.close();
    std::ofstream meta(path + ".txt");
    if (meta.is_open()) meta << width << " " << height << "\n";
    return true;
}

// Scrive un BMP 32 bit top-down da pixel RGBA8 (R nel byte basso, come il readback D3D12).
static bool WriteBmp32(const std::string& filename, const uint8_t* rgba, uint32_t width, uint32_t height,
                       uint32_t rowPitch) {
    if (!rgba || width == 0 || height == 0 || rowPitch < width * 4u) return false;
    std::ofstream out(filename, std::ios::binary);
    if (!out.is_open()) return false;

    const uint32_t imageSize = width * height * 4u;
    #pragma pack(push, 1)
    struct BMPHeader {
        uint16_t bfType{0x4D42}; // "BM"
        uint32_t bfSize{0};
        uint16_t bfReserved1{0};
        uint16_t bfReserved2{0};
        uint32_t bfOffBits{54};
        uint32_t biSize{40};
        int32_t  biWidth{0};
        int32_t  biHeight{0}; // negative for top-down
        uint16_t biPlanes{1};
        uint16_t biBitCount{32};
        uint32_t biCompression{0};
        uint32_t biSizeImage{0};
        int32_t  biXPelsPerMeter{2835};
        int32_t  biYPelsPerMeter{2835};
        uint32_t biClrUsed{0};
        uint32_t biClrImportant{0};
    } hdr;
    #pragma pack(pop)

    hdr.bfSize = 54u + imageSize;
    hdr.biWidth = (int32_t)width;
    hdr.biHeight = -(int32_t)height; // top-down
    hdr.biSizeImage = imageSize;
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));

    std::vector<uint8_t> row((size_t)width * 4u);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* s = rgba + (size_t)y * rowPitch;
        for (uint32_t x = 0; x < width; ++x) {
            // BMP stores BGRA, while the renderer uses RGBA.
            row[(size_t)x * 4u + 0] = s[(size_t)x * 4u + 2];
            row[(size_t)x * 4u + 1] = s[(size_t)x * 4u + 1];
            row[(size_t)x * 4u + 2] = s[(size_t)x * 4u + 0];
            row[(size_t)x * 4u + 3] = 0xFF;
        }
        out.write(reinterpret_cast<const char*>(row.data()), (std::streamsize)row.size());
    }
    return out.good();
}

static bool SaveXfbBmp(const uint8_t* xfb, const std::string& filename, uint32_t width = 640, uint32_t height = 480) {
    if (!xfb) return false;
    if (width < 16 || width > 720) width = 640;
    if (height < 16 || height > 576) height = 480;
    std::vector<uint32_t> pixels((size_t)width * height);
    ConvertXfbToRgba(xfb, width, height, pixels.data(), width, false, true,
                     XfbDeinterlace::Weave, true);
    return WriteBmp32(filename, reinterpret_cast<const uint8_t*>(pixels.data()), width, height, width * 4u);
}

static bool SaveD3d12Screenshot(const std::string& filename) {
    if (!g_GxD3d12Bridge) return false;
    auto pixels = g_GxD3d12Bridge->captureOutput();
    if (!pixels || pixels->rgba.empty() || !pixels->width || !pixels->height) return false;
    return WriteBmp32(filename, pixels->rgba.data(), pixels->width, pixels->height, pixels->width * 4u);
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    timeBeginPeriod(1);
    // Aggancia la console del processo genitore oppure alloca una nuova console companion
    const bool attachedParent = AttachConsole(ATTACH_PARENT_PROCESS) != FALSE;
    const bool allocatedConsole = !attachedParent && AllocConsole() != FALSE;
    const bool hasConsole = attachedParent || allocatedConsole;
    if (hasConsole) {
        FILE* fp = nullptr;
        freopen_s(&fp, "CONOUT$", "w", stdout);
        freopen_s(&fp, "CONOUT$", "w", stderr);
        freopen_s(&fp, "CONIN$", "r", stdin);
    }

    // Troncamento iniziale del log file
    FILE* fInit = fopen("native_runtime.log", "w");
    const bool logTruncated = (fInit != nullptr);
    if (fInit) fclose(fInit);

    Log("[BOOT] ============================================================");
    Log(std::string("[BOOT] Native runtime build commit: ") + WiiPort::BuildCommit());
    Log(std::string("[BOOT] Console: ") + (attachedParent ? "agganciata a processo genitore" : (allocatedConsole ? "allocata nuova console" : "nessuna console")));
    Log(std::string("[BOOT] Log file native_runtime.log: ") + (logTruncated ? "troncato, scrittura verbosa attiva" : "non apribile in scrittura"));
    Log("[PHASE 0/9] Avvio processo WinMain");
    Log("[MAIN] Avvio Wii Native Windows Runtime (Make Wii Great Again)...");

    // 0. Caricamento Configurazione
    Log("[PHASE 1/9] Caricamento configurazione");
    Log("[CONFIG] Ricerca config.ini...");
    if (!g_Config.LoadFromFile("config.ini")) {
        Log("[CONFIG] config.ini non trovato: uso valori di default ("
            + std::to_string(g_Config.windowWidth) + "x" + std::to_string(g_Config.windowHeight) +
            " extension=" + g_Config.extension + ")");
    }
    if (auto bt = g_Memory.ios.GetUsbBt()) {
        WiiPort::WiiExtType ext = WiiPort::WII_EXT_NUNCHUK;
        if (g_Config.extension == "classic") ext = WiiPort::WII_EXT_CLASSIC;
        else if (g_Config.extension == "none") ext = WiiPort::WII_EXT_NONE;
        bt->SetExtension(ext);
    }
    Log("[CONFIG] Caricata configurazione: " + std::to_string(g_Config.windowWidth) + "x" + std::to_string(g_Config.windowHeight) + " ext=" + g_Config.extension);

    // 0b. Supersampling interno opzionale (WII_SSAA=2); default 1 = nativo console
    if (const char* ssaa = std::getenv("WII_SSAA")) {
        const uint32_t scale = (uint32_t)std::clamp(std::atoi(ssaa), 1, (int)WiiPort::GXCommandProcessor::MAX_INTERNAL_SCALE);
        g_Memory.gx.SetInternalScale(scale);
        if (scale > 1) Log("[GX] Internal supersampling x" + std::to_string(scale));
        else Log("[GX] WII_SSAA=" + std::string(ssaa) + " -> scala interna " + std::to_string(scale));
    } else {
        Log("[GX] WII_SSAA non impostato: scala interna default");
    }

    // 0d. Input deterministico da script (WII_INPUT_SCRIPT=<file>).
    //     Formato: una maschera esadecimale per riga (frame N = riga N).
    //     Sovrascrive tastiera/mouse per il controller slot 0.
    if (const char* scriptPath = std::getenv("WII_INPUT_SCRIPT")) {
        if (WiiPort::InputManager::LoadInputScript(scriptPath)) {
            Log("[INPUT] Script input caricato: " + std::string(scriptPath));
        } else {
            Log("[INPUT] WII_INPUT_SCRIPT impostato ma file non leggibile: " + std::string(scriptPath));
        }
    }

    // 0c. Presentazione dell'interlacciato (XFB a campo singolo: TFBL == BFBL).
    //     default = weave (frame intero, come Dolphin); WII_DEINTERLACE=bob (o deinterlace=bob
    //     in config.ini) raddoppia le righe del campo corrente per chi preferisce togliere il
    //     combing. In nessun caso vengono spente righe: il testo resta a piena risoluzione.
    {
        std::string mode = g_Config.deinterlace;
        if (const char* env = std::getenv("WII_DEINTERLACE")) mode = env;
        bool ok = true;
        const WiiPort::XfbDeinterlace dm = WiiPort::ParseXfbDeinterlace(mode, &ok);
        if (!ok) Log("[VI] WII_DEINTERLACE/deinterlace non riconosciuto (\"" + mode + "\"): uso weave");
        g_Renderer.SetDeinterlace(dm);
        Log(std::string("[VI] Presentazione interlacciato: ") + (dm == WiiPort::XfbDeinterlace::Bob ? "bob (righe del campo raddoppiate)" : "weave (frame intero)"));
    }
    // 0b-bis. Filtro texture GX: gx_filter=hw (default) segue i bit di TexMode0,
    //         gx_filter=fast forza il point sampling del livello 0 (alias legacy
    //         WII_TEX_FILTER=nearest); WII_GX_FILTER ha precedenza sulla config.
    {
        const std::string mode = WiiPort::ResolveGxFilterMode(g_Config);
        const bool hw = WiiPort::GxFilterFollowsHardware(mode);
        g_Memory.gx.SetTextureFilterEnabled(hw);
        Log(std::string("[GX] Filtro texture: ") + (hw ? "hw (segue TexMode0)" : "fast (point sampling livello 0)") +
            (mode.empty() ? "" : " [" + mode + "]"));
    }

    // 0c-bis. Filtro di ingrandimento del presenter. Default "sharp": si campiona al centro
    //        del texel, quindi ogni riga del font 8x16 della console resta a piena luminosita'
    //        (con "linear" la riga di base dei glifi viene sfumata via e il testo sembra
    //        tagliato in basso). WII_PRESENT_FILTER=linear riporta al bilineare.
    {
        std::string mode = "sharp";
        if (const char* env = std::getenv("WII_PRESENT_FILTER")) mode = env;
        const bool linear = (mode == "linear" || mode == "bilinear" || mode == "smooth" || mode == "off");
        g_Renderer.SetPresentSharp(!linear);
        Log(std::string("[VI] Ingrandimento presenter: ") +
            (linear ? "linear (morbido, sfuma il testo)" : "sharp (centro texel, testo nitido)"));
    }

    // 0d. Dump opzionale del frame presentato (post YUYV->RGBA), per confronti con Dolphin.
    if (const char* dumpPath = std::getenv("WII_PRESENT_DUMP")) {
        if (dumpPath[0] != '\0') {
            g_Renderer.SetPresentedFrameDump(true, dumpPath);
            Log(std::string("[VI] Dump del frame presentato su ") + dumpPath);
        }
    }
    // 0e. Cattura deterministica per il confronto frame (vedi docs/visual-parity-plan.md):
    //     WII_DUMP_FRAME=N cattura una volta sola il frame N, WII_XFB_DUMP=<path> ne salva
    //     l'XFB grezzo, WII_QUIT_AFTER=N esce dopo N frame presentati.
    static uint64_t s_DumpFrameAt = 0;
    static uint64_t s_QuitAfterFrames = 0;
    static bool s_DumpFrameDone = false;
    static std::string s_DumpPresentPath;
    static std::string s_XfbDumpPath;
    if (const char* env = std::getenv("WII_DUMP_FRAME")) s_DumpFrameAt = std::strtoull(env, nullptr, 10);
    if (const char* env = std::getenv("WII_QUIT_AFTER")) s_QuitAfterFrames = std::strtoull(env, nullptr, 10);
    if (const char* env = std::getenv("WII_PRESENT_DUMP")) s_DumpPresentPath = env;
    if (const char* env = std::getenv("WII_XFB_DUMP")) s_XfbDumpPath = env;
    if (s_DumpFrameAt != 0) {
        Log("[VI] Cattura deterministica: frame " + std::to_string(s_DumpFrameAt) +
            (s_XfbDumpPath.empty() ? "" : " (XFB su " + s_XfbDumpPath + ")"));
    }

    // 1. Creazione Finestra Win32 Nativa
    Log("[PHASE 2/9] Creazione finestra Win32 nativa");
    const wchar_t CLASS_NAME[] = L"WiiNativeGameWindow";

    WNDCLASSW wc = {};
    wc.lpfnWndProc   = WindowProc;
    wc.hInstance     = hInstance;
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);

    Log("[WINDOW] Registrazione classe finestra...");
    ATOM classAtom = RegisterClassW(&wc);
    Log("[WINDOW] RegisterClassW -> atom=" + std::to_string((unsigned)classAtom));

    const std::wstring initialTitle = FormatWiimoteWindowTitle(0, false);
    Log("[WINDOW] CreateWindowExW " + std::to_string(g_Config.windowWidth) + "x" + std::to_string(g_Config.windowHeight) + "...");
    HWND hwnd = CreateWindowExW(
        0, CLASS_NAME, initialTitle.c_str(),
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, g_Config.windowWidth, g_Config.windowHeight,
        nullptr, nullptr, hInstance, nullptr
    );

    if (!hwnd) {
        Log("[WINDOW] Creazione finestra fallita: GetLastError=" + std::to_string((unsigned long)GetLastError()));
        Log("[MAIN] Impossibile creare la finestra principale.");
        return 1;
    }
    {
        char hbuf[96];
        snprintf(hbuf, sizeof(hbuf), "[WINDOW] Finestra creata: hwnd=%p", (void*)hwnd);
        Log(hbuf);
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    Log("[WINDOW] ShowWindow e UpdateWindow completati");

    // 2. Inizializzazione Sottosistemi Hardware Windows
    // Backbuffer = client area effettiva (come Dolphin), non la dimensione esterna configurata.
    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    const uint32_t clientW = (clientRect.right > clientRect.left) ? (uint32_t)(clientRect.right - clientRect.left) : g_Config.windowWidth;
    const uint32_t clientH = (clientRect.bottom > clientRect.top) ? (uint32_t)(clientRect.bottom - clientRect.top) : g_Config.windowHeight;
    Log("[WINDOW] Client area: " + std::to_string(clientW) + "x" + std::to_string(clientH));

    Log("[PHASE 3/9] Inizializzazione DirectX 12");
    const std::string gxMode = WiiPort::ResolveGxBackendMode(g_Config);
    const bool wantD3d12 = WiiPort::GxBackendIsD3d12(gxMode);
    bool d3d12Active = false;
    if (wantD3d12) {
        double scale = 1.0;
        if (const char* envScale = std::getenv("WII_RENDER_SCALE")) {
            char* end = nullptr;
            const double parsed = std::strtod(envScale, &end);
            if (!end || end == envScale || *end != '\0' || !std::isfinite(parsed)) {
                Log("[d3d12] WII_RENDER_SCALE non valido (\"" + std::string(envScale) + "\"): uso 1.0");
            } else {
                scale = std::clamp(parsed, 0.5, 6.0);
            }
        }
        try {
            g_GxD3d12Renderer.initialize(hwnd, clientW, clientH, scale, 16.0 / 9.0);
            g_GxD3d12Bridge = std::make_unique<GxD3d12Bridge>(g_Memory.gx, g_GxD3d12Renderer,
                [](const std::string& m) { Log(m); });
            g_Memory.gx.SetRawSink(g_GxD3d12Bridge.get());
            g_GxD3d12Active.store(true, std::memory_order_release);
            d3d12Active = true;
            Log("[d3d12] Renderer D3D12 attivo (scala x" + std::to_string(g_GxD3d12Renderer.render_scale()) +
                ", output " + std::to_string(clientW) + "x" + std::to_string(clientH) + ") [" + gxMode + "]");
            if (!s_XfbDumpPath.empty()) {
                Log("[d3d12] WII_XFB_DUMP non disponibile con renderer D3D12: dump XFB grezzo ignorato");
            }
        } catch (const std::exception& e) {
            Log(std::string("[d3d12] Inizializzazione renderer D3D12 fallita: ") + e.what());
            if (g_GxD3d12Bridge) {
                {
                    std::lock_guard lock(g_GxD3d12Bridge->mutex());
                    g_Memory.gx.SetRawSink(nullptr);
                }
                g_GxD3d12Bridge.reset();
            }
            try { g_GxD3d12Renderer.shutdown(); } catch (...) {}
            g_GxD3d12Active.store(false, std::memory_order_release);
        }
    }
    if (d3d12Active) {
        // Il renderer D3D12 possiede device, swapchain e presentazione; il vecchio presenter resta spento.
    } else if (!g_Renderer.Initialize(hwnd, clientW, clientH)) {
        Log("[D3D12] Inizializzazione DirectX 12 non riuscita, prosecuzione in modalita headless.");
        Log("[MAIN] Inizializzazione DirectX 12 non riuscita, prosecuzione in modalita headless.");
    } else {
        // Backend GX su GPU: condivide il device D3D12 del presenter. Il front-end GX
        // (FIFO/XF/lighting) resta su CPU; rasterizzazione, TEV, blend/z ed EFB girano
        // in DirectX 12. Qualsiasi batch rifiutato ripiega sul rasterizzatore CPU.
        if (wantD3d12) {
            if (g_GxBackend.Initialize(g_Renderer.device, [](const char* m) { Log(m); })) {
                g_Memory.gx.hwBackend = &g_GxBackend;
                g_Memory.gx.hwEnabled = true;
                Log("[GX-D3D12] GPU Wii emulata da DirectX 12 (raster/TEV/EFB su GPU; fallback CPU per batch non supportati) [" + gxMode + "]");
            } else {
                Log("[GX-D3D12] Inizializzazione backend DirectX 12 fallita: rasterizzatore CPU [" + gxMode + "]");
            }
        } else {
            Log(std::string("[GX] Backend GX su CPU (gx_backend=") + gxMode + ")");
        }
        // Disegna subito il primo frame scuro per evitare qualsiasi flash bianco
        Log("[D3D12] Render primo frame scuro...");
        g_Renderer.RenderFrame(g_Memory.gx.vertexOutputBuffer, nullptr);
        Log("[D3D12] Primo frame scuro inviato al presenter");
    }

    Log("[PHASE 4/9] Inizializzazione audio, input, callback IOS e diagnostica crash");
    if (!g_Audio.Initialize(48000)) {
        Log("[AUDIO] Inizializzazione XAudio2 fallita: il gioco prosegue senza audio");
    }
    g_Audio.SetMasterVolume(g_Config.masterVolume);
    Log("[AUDIO] Volume master impostato: " + std::to_string(g_Config.masterVolume));
    Log("[AUDIO] Registrazione callback AI DMA...");
    g_Memory.onAiDma = [](const int16_t* samples, uint32_t sampleCount, uint32_t sampleRate) {
        // Diagnostica PCM: buffer guest big-endian, coppie [R, L] per frame.
        double sumSq = 0.0;
        uint32_t peak = 0, nonzero = 0;
        for (uint32_t i = 0; i < sampleCount; ++i) {
            const int16_t sv = (int16_t)WII_BYTESWAP16((uint16_t)samples[i]);
            const int32_t a = sv < 0 ? -(int32_t)sv : (int32_t)sv;
            if ((uint32_t)a > peak) peak = (uint32_t)a;
            if (sv != 0) ++nonzero;
            sumSq += (double)sv * (double)sv;
        }
        g_AiDmaCount.fetch_add(1, std::memory_order_relaxed);
        g_AiDmaSamples.fetch_add(sampleCount, std::memory_order_relaxed);
        g_AiDmaNonZero.fetch_add(nonzero, std::memory_order_relaxed);
        if (peak > g_AiDmaPeak.load(std::memory_order_relaxed)) g_AiDmaPeak.store(peak, std::memory_order_relaxed);
        g_AiDmaSumSq.store(g_AiDmaSumSq.load(std::memory_order_relaxed) + sumSq, std::memory_order_relaxed);
        // AI_VOL: byte basso = L, byte alto = R (0xFF = pieno). aiVol==0 non
        // scritto dal gioco: trattato come unity per non azzerare titoli/homebrew.
        float gainL = 1.0f, gainR = 1.0f;
        const uint32_t v = g_Memory.aiVol;
        if (v != 0u) {
            gainL = (float)(v & 0xFFu) / 255.0f;
            gainR = (float)((v >> 8) & 0xFFu) / 255.0f;
        }
        g_Audio.StreamSamples(samples, sampleCount, sampleRate, gainL, gainR);
    };
    if (auto bt = g_Memory.ios.GetUsbBt()) {
        bt->onSpeakerSamples = [](const int16_t* samples, size_t count, uint32_t sampleRate) {
            g_Audio.StreamSpeakerSamples(samples, count, sampleRate);
        };
        Log("[AUDIO] Callback speaker Wiimote registrata");
    }
    Log("[AUDIO] Callback AI DMA registrata");
    {
        // Tastiera HID USB virtuale (/dev/usb/oh0 e /dev/usb/hid): report boot
        // da tastiera host (messaggi finestra + stato tasti con focus).
        auto kbdReport = [hwnd]() -> std::array<uint8_t, 8> {
            std::array<uint8_t, 8> rep{};
            const bool focus = (GetForegroundWindow() == hwnd);
            auto down = [&](int vk) -> bool {
                return g_Input.msgKeys[vk] || (focus && ((GetAsyncKeyState(vk) & 0x8000) != 0));
            };
            uint8_t mod = 0;
            if (down(VK_LCONTROL)) mod |= 0x01;
            if (down(VK_LSHIFT)) mod |= 0x02;
            if (down(VK_LMENU)) mod |= 0x04;
            if (down(VK_LWIN)) mod |= 0x08;
            if (down(VK_RCONTROL)) mod |= 0x10;
            if (down(VK_RSHIFT)) mod |= 0x20;
            if (down(VK_RMENU)) mod |= 0x40;
            rep[0] = mod;
            int n = 0;
            auto addKey = [&](bool pressed, uint8_t code) {
                if (pressed && n < 6) rep[2 + n++] = code;
            };
            for (int vk = 'A'; vk <= 'Z'; ++vk) addKey(down(vk), (uint8_t)(0x04 + (vk - 'A')));
            for (int i = 0; i < 9; ++i) addKey(down('1' + i), (uint8_t)(0x1E + i));
            addKey(down('0'), 0x27);
            addKey(down(VK_RETURN), 0x28);
            addKey(down(VK_ESCAPE), 0x29);
            addKey(down(VK_BACK), 0x2A);
            addKey(down(VK_TAB), 0x2B);
            addKey(down(VK_SPACE), 0x2C);
            for (int i = 0; i < 12; ++i) addKey(down(VK_F1 + i), (uint8_t)(0x3A + i));
            addKey(down(VK_RIGHT), 0x4F);
            addKey(down(VK_LEFT), 0x50);
            addKey(down(VK_DOWN), 0x51);
            addKey(down(VK_UP), 0x52);
            addKey(down(VK_HOME), 0x4A);
            addKey(down(VK_PRIOR), 0x4B);
            addKey(down(VK_NEXT), 0x4E);
            addKey(down(VK_END), 0x4D);
            addKey(down(VK_DELETE), 0x4C);
            addKey(down(VK_INSERT), 0x49);
            return rep;
        };
        if (auto oh0 = g_Memory.ios.GetUsbOh0()) oh0->pollKeyboard = kbdReport;
        if (auto hid = g_Memory.ios.GetUsbHid()) hid->pollKeyboard = kbdReport;
        Log("[INPUT] Callback tastiera USB virtuale (OH0/HID) registrata");
    }
    if (auto stm = g_Memory.ios.GetStm()) {
        stm->onPowerOff = []() {
            Log("[STM] Shutdown ricevuto dal titolo su /dev/stm/immediate.");
            g_IsRunning = false;
        };
        stm->onHotReset = []() {
            Log("[STM] HotReset ricevuto dal titolo su /dev/stm/immediate.");
            g_IsRunning = false;
        };
        Log("[STM] Callback power/hot-reset registrati");
    }

    // Install unhandled exception / terminate diagnostics so silent thread exits are logged
    Log("[CRASH] Installazione handler SEH e std::terminate...");
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* ep) -> LONG {
        DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
        void* addr = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : nullptr;
        char buf[256];
        snprintf(buf, sizeof(buf), "[CRASH] SEH Exception code=0x%08lX hostAddr=%p guestPC=0x%08X sp=0x%08X lr=0x%08X curTh=0x%08X",
            (unsigned long)code, addr, g_GameContext.pc, g_GameContext.r[1], g_GameContext.lr, g_Memory.activeGuestThread);
        Log(buf);
        return EXCEPTION_EXECUTE_HANDLER;
    });
    std::set_terminate([]() {
        char buf[256];
        snprintf(buf, sizeof(buf), "[CRASH] std::terminate guestPC=0x%08X sp=0x%08X lr=0x%08X curTh=0x%08X",
            g_GameContext.pc, g_GameContext.r[1], g_GameContext.lr, g_Memory.activeGuestThread);
        Log(buf);
        std::abort();
    });
    Log("[CRASH] Handler SEH e std::terminate installati");

    // 3. Avvio del thread CPU (Gioco Wii Ricompilato)
    Log("[PHASE 5/9] Avvio thread CPU ricompilata");
    // Stack 16 MB: la ricorsione ospite degli script FE annida frame C++ e SmallCallStack sul thread CPU.
    HANDLE gameThread = CreateThread(nullptr, 16 * 1024 * 1024, [](LPVOID) -> DWORD {
        Log("[NATIVE] Avvio del thread CPU ricompilata...");
        try {
            Log("[NATIVE] Chiamata StartRecompiledGame()...");
            int rc = StartRecompiledGame();
            char buf[160];
            snprintf(buf, sizeof(buf), "[NATIVE] StartRecompiledGame returned rc=%d guestPC=0x%08X lr=0x%08X",
                rc, g_GameContext.pc, g_GameContext.lr);
            Log(buf);
            if (rc != 0) {
                Log("[NATIVE] StartRecompiledGame con codice diverso da zero: richiesta chiusura runtime");
                g_IsRunning = false;
            }
        } catch (const WiiPort::PPCLongJmpException& lj) {
            char buf[160];
            snprintf(buf, sizeof(buf), "[CRASH] Uncaught PPCLongJmpException target=0x%08X guestPC=0x%08X curTh=0x%08X",
                lj.targetLr, g_GameContext.pc, g_Memory.activeGuestThread);
            Log(buf);
        } catch (const std::exception& ex) {
            Log(std::string("[CRASH] std::exception in gameThread: ") + ex.what());
        } catch (...) {
            Log("[CRASH] Unknown exception in gameThread");
        }
        return 0;
    }, nullptr, 0, nullptr);
    if (!gameThread) {
        Log("[CRASH] CreateThread gameThread fallito");
    }
    Log("[PHASE 5/9] Thread CPU avviato");

    // 4. Main Event Loop di Windows & Presenter Grafico / Input Polling
    Log("[PHASE 6/9] Main loop Win32 / presenter / input");
    bool firstLoopLogged = false;
    bool firstFramePresentedLogged = false;
    MSG msg = {};
    while (g_IsRunning) {
        if (!firstLoopLogged) {
            firstLoopLogged = true;
            Log("[LOOP] Primo giro del main loop");
        }
        const ULONGLONG powerDeadline = g_StmPowerDeadlineMs.load();
        if (powerDeadline != 0 && GetTickCount64() >= powerDeadline) {
            Log("[STM] Timeout attesa shutdown ospite; chiusura runtime.");
            g_IsRunning = false;
            break;
        }
        if (g_Memory.guestExitRequested.load(std::memory_order_acquire)) {
            Log("[EXIT] Uscita ospite richiesta: chiusura runtime.");
            g_IsRunning = false;
            break;
        }
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                Log("[LOOP] WM_QUIT ricevuto");
                g_IsRunning = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (g_GxD3d12Active.load(std::memory_order_acquire) && g_GxD3d12Bridge) {
            const uint64_t pending = g_GxD3d12ResizePending.exchange(0, std::memory_order_acq_rel);
            if (pending != 0) {
                const uint32_t w = (uint32_t)(pending >> 32), h = (uint32_t)(pending & 0xFFFFFFFFu);
                if (w && h) {
                    Log("[d3d12] Resize output: " + std::to_string(w) + "x" + std::to_string(h));
                    g_GxD3d12Bridge->resizeOutput(w, h);
                }
            }
        }

        // Polling Input (Xbox Controller + Mouse IR/Click + Tastiera).
        // Con WII_INPUT_SCRIPT la riga N e' lo stato del frame XFB N: il loop gira
        // molte volte per frame, quindi lo script avanza solo su un nuovo XFB.
        if (!WiiPort::InputManager::IsInputScriptActive()) {
            g_Input.Poll(hwnd);
        } else {
            static uint64_t s_LastScriptPollSeq = ~0ULL;
            const uint64_t scriptSeq = g_Memory.xfbSeq.load(std::memory_order_relaxed);
            if (scriptSeq != s_LastScriptPollSeq) {
                s_LastScriptPollSeq = scriptSeq;
                g_Input.Poll(hwnd);
            }
        }
        {
            const auto& st = g_Input.controllerState[0];
            uint16_t b = 0;
            if (st.dpadLeft)  b |= 0x0001u;
            if (st.dpadRight) b |= 0x0002u;
            if (st.dpadDown)  b |= 0x0004u;
            if (st.dpadUp)    b |= 0x0008u;
            if (st.btnPlus)   b |= 0x0010u;
            if (st.btn2)      b |= 0x0100u;
            if (st.btn1)      b |= 0x0200u;
            if (st.btnB)      b |= 0x0400u;
            if (st.btnA)      b |= 0x0800u;
            if (st.btnMinus)  b |= 0x1000u;
            if (st.btnHome)   b |= 0x8000u;
            g_Memory.wpadButtons.store(b | st.mouseDpad, std::memory_order_relaxed);
            static uint16_t s_lastLoggedButtons = 0;
            if (b != s_lastLoggedButtons) {
                char ibuf[64];
                snprintf(ibuf, sizeof(ibuf), "[INPUT] buttons=0x%04X", b);
                Log(ibuf);
                s_lastLoggedButtons = b;
            }
            auto& dst = g_Memory.ios.btPadInput[0];
            dst.buttons  = b;
            dst.irX      = st.irX;
            dst.irY      = st.irY;
            dst.nunchukX = st.nunchukStickX;
            dst.nunchukY = st.nunchukStickY;
            dst.nunchukC = st.btnC;
            dst.nunchukZ = st.btnZ;
            dst.accelX   = st.accelX;
            dst.accelY   = st.accelY;
            dst.accelZ   = st.accelZ;
            dst.gyroPitch = st.gyroPitch;
            dst.gyroYaw   = st.gyroYaw;
            dst.gyroRoll  = st.gyroRoll;
            dst.nunchukAccelX = st.nunchukAccelX;
            dst.nunchukAccelY = st.nunchukAccelY;
            dst.nunchukAccelZ = st.nunchukAccelZ;
            dst.ccLeftX  = st.nunchukStickX;
            dst.ccLeftY  = st.nunchukStickY;
            dst.ccRightX = st.rightStickX;
            dst.ccRightY = st.rightStickY;
            dst.ccTrigL  = st.triggerL;
            dst.ccTrigR  = st.triggerR;
            uint16_t cc = 0;
            if (st.btnA)      cc |= WiiPort::WiiClassicBtn::A;
            if (st.ccBtnB)    cc |= WiiPort::WiiClassicBtn::B;
            if (st.btnX)      cc |= WiiPort::WiiClassicBtn::X;
            if (st.btnY)      cc |= WiiPort::WiiClassicBtn::Y;
            if (st.btnL)      cc |= WiiPort::WiiClassicBtn::L;
            if (st.btnR)      cc |= WiiPort::WiiClassicBtn::R;
            if (st.btnZL)     cc |= WiiPort::WiiClassicBtn::ZL;
            if (st.btnZR)     cc |= WiiPort::WiiClassicBtn::ZR;
            if (st.btnPlus)   cc |= WiiPort::WiiClassicBtn::PLUS;
            if (st.btnMinus)  cc |= WiiPort::WiiClassicBtn::MINUS;
            if (st.btnHome)   cc |= WiiPort::WiiClassicBtn::HOME;
            if (st.dpadUp)    cc |= WiiPort::WiiClassicBtn::UP;
            if (st.dpadDown)  cc |= WiiPort::WiiClassicBtn::DOWN;
            if (st.dpadLeft)  cc |= WiiPort::WiiClassicBtn::LEFT;
            if (st.dpadRight) cc |= WiiPort::WiiClassicBtn::RIGHT;
            dst.ccButtons = cc;
        }
        for (uint32_t slot = 0; slot < 4u; ++slot) {
            const auto& s = g_Input.controllerState[slot];
            auto& gc = g_Memory.siPadInput[slot];
            gc.connected = (slot == 0u) ? true : g_Input.xinputConnected[slot];
            if (!gc.connected) {
                gc.buttons = 0;
                gc.stickX = gc.stickY = gc.substickX = gc.substickY = 128;
                gc.trigL = gc.trigR = 0;
                continue;
            }
            uint16_t gb = 0;
            if (s.dpadLeft)  gb |= 0x0001u;
            if (s.dpadRight) gb |= 0x0002u;
            if (s.dpadDown)  gb |= 0x0004u;
            if (s.dpadUp)    gb |= 0x0008u;
            if (s.btnZR)     gb |= 0x0010u; // Z
            if (s.btnR)      gb |= 0x0020u; // R
            if (s.btnL)      gb |= 0x0040u; // L
            if (s.btnA)      gb |= 0x0100u; // A
            if (s.ccBtnB)    gb |= 0x0200u; // B
            if (s.btnX)      gb |= 0x0400u; // X
            if (s.btnY)      gb |= 0x0800u; // Y
            if (s.btnPlus)   gb |= 0x1000u; // START
            gc.buttons   = gb;
            gc.stickX    = (uint8_t)std::clamp<int>(128 + (int)std::lround(s.nunchukStickX * 127.0f), 0, 255);
            gc.stickY    = (uint8_t)std::clamp<int>(128 + (int)std::lround(s.nunchukStickY * 127.0f), 0, 255);
            gc.substickX = (uint8_t)std::clamp<int>(128 + (int)std::lround(s.rightStickX * 127.0f), 0, 255);
            gc.substickY = (uint8_t)std::clamp<int>(128 + (int)std::lround(s.rightStickY * 127.0f), 0, 255);
            gc.trigL     = (uint8_t)std::clamp<int>((int)std::lround(s.triggerL * 255.0f), 0, 255);
            gc.trigR     = (uint8_t)std::clamp<int>((int)std::lround(s.triggerR * 255.0f), 0, 255);
        }
        {
            auto bt = g_Memory.ios.GetUsbBt();
            const uint8_t btLeds = bt ? bt->playerLeds.load(std::memory_order_relaxed) : 0u;
            const bool btRumble = bt ? bt->rumbleActive.load(std::memory_order_relaxed) : false;
            for (uint32_t slot = 0; slot < 4u; ++slot) {
                const bool rumble = g_Memory.siRumble[slot] || (slot == 0u && btRumble);
                g_Input.ApplyFeedback(slot, rumble, (slot == 0u) ? btLeds : 0u);
            }
            const bool titleRumble = g_Memory.siRumble[0] || btRumble;
            static uint8_t s_lastTitleLeds = 0;
            static bool s_lastTitleRumble = false;
            if (btLeds != s_lastTitleLeds || titleRumble != s_lastTitleRumble) {
                s_lastTitleLeds = btLeds;
                s_lastTitleRumble = titleRumble;
                const std::wstring title = FormatWiimoteWindowTitle(btLeds, titleRumble);
                SetWindowTextW(hwnd, title.c_str());
            }
        }

        // Il guest puo' scrivere direttamente nell'XFB senza cambiare la seq VI.
        // In quel caso ripresenta al ritmo del display per rendere visibili le modifiche.
        static uint64_t s_LastRenderedXfbSeq = ~0ULL;
        static uint64_t s_LastFieldSeq = 0;
        static ULONGLONG s_LastPresentTick = 0;
        static ULONGLONG s_StartTick = GetTickCount64();
        static ULONGLONG s_LastProfTick = s_StartTick;
        static ULONGLONG s_LastBmpTick = s_StartTick;
        const uint64_t curXfbSeq = g_Memory.xfbSeq.load(std::memory_order_acquire);
        const ULONGLONG nowTick = GetTickCount64();
        const bool xfbChanged = (curXfbSeq != s_LastRenderedXfbSeq);
        // Campi separati (TFBL != BFBL): NON e' il caso normale. Molti titoli, libogc compreso,
        // usano TFBL come doppio buffer e riscrivono solo quello, lasciando BFBL al valore
        // precedente: i due puntatori risultano diversi pur essendo ogni buffer un frame INTERO.
        // Presentare "una riga si' e una no" dimezzava la risoluzione verticale e tagliava a
        // meta' i glifi del font della console (le righe dispari non venivano mai mostrate).
        // Default: si presenta il buffer corrente intero. WII_FIELDS=separate riporta al
        // comportamento a campo singolo per i rari titoli con campi davvero distinti.
        static const bool s_FieldsSeparate = []() {
            const char* env = std::getenv("WII_FIELDS");
            if (!env) return false;
            const std::string v = env;
            return v == "separate" || v == "fields" || v == "half" || v == "1";
        }();
        static bool s_FieldLogged = false;
        const bool fieldSeparated = g_Memory.ViInterlaced() && g_Memory.FieldSeparated();
        if (fieldSeparated && !s_FieldLogged) {
            s_FieldLogged = true;
            Log(std::string("[VI] TFBL != BFBL: ") + (s_FieldsSeparate
                ? "presento il solo campo corrente (WII_FIELDS=separate)"
                : "presento il frame intero del buffer corrente (default)"));
        }
        const bool fieldMode = fieldSeparated && s_FieldsSeparate;
        const uint64_t curFieldSeq = fieldMode ? g_Memory.viFieldSeq.load(std::memory_order_acquire) : 0;
        const bool fieldChanged = fieldMode && curFieldSeq != s_LastFieldSeq;
        const bool refreshDue = WiiPort::XfbRefreshDue(nowTick, s_LastPresentTick);
        if (g_GxD3d12Active.load(std::memory_order_acquire)) {
            // I giochi con GX presentano dentro OnRawEFBCopy sul thread guest; quelli
            // software (nessuna attivita' GX) presentano qui l'XFB raw.
            if (g_GxD3d12Bridge && !g_GxD3d12Bridge->gxUsed() && (xfbChanged || refreshDue)) {
                if (g_GxD3d12Bridge->presentRawXfb(g_Memory.GetXfbHost(), g_Memory.xfbWidth, g_Memory.xfbHeight)) {
                    s_LastRenderedXfbSeq = curXfbSeq;
                    s_LastPresentTick = nowTick;
                }
            }
            if (!firstFramePresentedLogged && g_GxD3d12Bridge) {
                const uint64_t serial = g_GxD3d12Bridge->lastOutputSerial();
                if (serial != 0) {
                    firstFramePresentedLogged = true;
                    Log("[LOOP] Primo frame guest presentato (D3D12 serial=" + std::to_string(serial) + ")");
                }
            }
            if (!s_DumpFrameDone && s_DumpFrameAt != 0 && curXfbSeq >= s_DumpFrameAt) {
                s_DumpFrameDone = true;
                if (!s_DumpPresentPath.empty()) {
                    if (SaveD3d12Screenshot(s_DumpPresentPath))
                        Log("[d3d12] Frame " + std::to_string(s_DumpFrameAt) + " salvato su " + s_DumpPresentPath);
                    else
                        Log("[d3d12] Cattura frame " + std::to_string(s_DumpFrameAt) + " non disponibile");
                }
            }
            Sleep(1);
        } else if (g_Renderer.device && (xfbChanged || fieldChanged || g_Renderer.resizeDirty || refreshDue)) {
            float dispAspect = g_Config.aspectRatio;
            if (dispAspect == 0.0f || (dispAspect < 0.0f && dispAspect > -1.5f)) {
                // Presenter stile Dolphin (CalculateDrawAspectRatio):
                //  0 = Auto: aspect dai registri timing VI del guest
                // -1 = ForceWide: aspect VI scalato a 16:9 (x 4:3)
                const float va = g_Memory.GuestViAspect();
                if (va > 0.0f) {
                    dispAspect = (dispAspect < 0.0f) ? va * (4.0f / 3.0f) : va;
                } else if (dispAspect < 0.0f) {
                    dispAspect = 16.0f / 9.0f; // fallback ForceWide standard
                } else {
                    const uint32_t fw = g_Memory.xfbWidth, fh = g_Memory.xfbHeight;
                    if (g_Memory.viRefreshHz == 50u) {
                        dispAspect = (fw >= 800u) ? (16.0f / 9.0f) : (4.0f / 3.0f); // PAL 576 -> 4:3, PAL wide -> 16:9
                    } else {
                        const float r = fh ? ((float)fw / (float)fh) : (4.0f / 3.0f);
                        dispAspect = (r < 1.6f) ? (4.0f / 3.0f) : ((r < 2.0f) ? (16.0f / 9.0f) : r);
                    }
                }
            } else if (dispAspect <= -1.5f) {
                // Stretch: riempi la finestra (aspect della finestra stessa)
                dispAspect = (g_Renderer.height > 0) ? (float)g_Renderer.width / (float)g_Renderer.height : (16.0f / 9.0f);
            }
            g_Renderer.SetDisplayAspect(dispAspect);
            g_Renderer.SetInterlaced(g_Memory.ViInterlaced() && !fieldMode);
            s_LastFieldSeq = curFieldSeq;
            // Cattura deterministica: aggancia il frame N prima di presentarlo, e esce dopo N.
            if (!s_DumpFrameDone && s_DumpFrameAt != 0 && curXfbSeq >= s_DumpFrameAt) {
                s_DumpFrameDone = true;
                if (!s_DumpPresentPath.empty()) g_Renderer.DumpNextPresentedFrame(s_DumpPresentPath);
                if (!s_XfbDumpPath.empty() &&
                    SaveXfbRaw(fieldMode ? g_Memory.GetFieldHost() : g_Memory.GetXfbHost(),
                               s_XfbDumpPath, g_Memory.xfbWidth, g_Memory.xfbHeight)) {
                    Log("[VI] XFB grezzo salvato su " + s_XfbDumpPath);
                }
            }
            uint64_t ur0 = ProfUs();
            // Snapshot coerente: host pointer letto dopo seq; se il guest ha scritto un
            // nuovo TFBL nel frattempo, presentiamo il buffer piu' recente (frame completo:
            // lo store TFBL arriva solo a disegno finito) e registriamo la seq corrente.
            const uint8_t* xfbHostPtr = fieldMode ? g_Memory.GetFieldHost() : g_Memory.GetXfbHost();
            const uint64_t presentedSeq = g_Memory.xfbSeq.load(std::memory_order_acquire);
            g_Renderer.RenderFrame(g_Memory.gx.vertexOutputBuffer,
                                   xfbHostPtr,
                                   g_Memory.xfbWidth, g_Memory.xfbHeight, presentedSeq,
                                   fieldMode, g_Memory.viCurrentFieldTop);
            s_LastPresentTick = nowTick;
            if (!firstFramePresentedLogged) {
                firstFramePresentedLogged = true;
                Log("[LOOP] Primo frame guest presentato: XFB " + std::to_string(g_Memory.xfbWidth) + "x" +
                    std::to_string(g_Memory.xfbHeight) + " seq=" + std::to_string(presentedSeq) +
                    " fieldMode=" + (fieldMode ? "1" : "0"));
            }
            g_Prof.usUiRender += ProfUs() - ur0;
            g_Prof.uiFrames++;
            s_LastRenderedXfbSeq = presentedSeq;
            g_Memory.frameReady = false;
        } else {
            Sleep(1);
        }

        if (s_QuitAfterFrames != 0 && g_Prof.xfbCount.load(std::memory_order_relaxed) >= s_QuitAfterFrames) {
            Log("[LOOP] WII_QUIT_AFTER=" + std::to_string(s_QuitAfterFrames) + " frame raggiunti: uscita");
            g_IsRunning = false;
        }
        if (const char* exMs = std::getenv("WII_EXIT_MS")) {
            ULONGLONG lim = std::strtoull(exMs, nullptr, 10);
            if (lim > 0 && (nowTick - s_StartTick) >= lim) {
                Log("[LOOP] WII_EXIT_MS=" + std::string(exMs) + " raggiunti: uscita");
                g_IsRunning = false;
            }
        }
        if ((nowTick - s_LastProfTick) >= 2000ULL) {
            s_LastProfTick = nowTick;
            if (g_GxD3d12Active.load(std::memory_order_acquire) && g_GxD3d12Bridge) {
                const auto st = g_GxD3d12Bridge->stats();
                const auto rs = g_GxD3d12Bridge->rendererStats();
                char lbuf[2048];
                snprintf(lbuf, sizeof(lbuf),
                    "[d3d12] stats draws=%llu verts=%llu skipped=%llu drawErr=%llu copyErr=%llu palErr=%llu "
                    "packets=%llu presents=%llu raw=%llu copies=%llu texDecodes=%llu texHits=%llu texEvict=%llu pending=%zu | "
                    "gpu presents=%llu textures=%llu states=%llu validation=%u submit=%.2fms present=%.2fms | "
                    "prof gxcyc=%llu wgcyc=%llu dispcyc=%llu stepcyc=%llu usgx=%llu sleep=%llu usax=%llu interp=%llu steps=%llu disp=%llu ax=%llu",
                    (unsigned long long)st.draws, (unsigned long long)st.vertices,
                    (unsigned long long)st.skippedPrimitives, (unsigned long long)st.drawErrors,
                    (unsigned long long)st.copyErrors, (unsigned long long)st.paletteErrors,
                    (unsigned long long)st.packets, (unsigned long long)st.presents,
                    (unsigned long long)st.rawPresents,
                    (unsigned long long)st.copies, (unsigned long long)st.textureDecodes,
                    (unsigned long long)st.textureHits, (unsigned long long)st.textureEvictions,
                    st.pendingDraws, (unsigned long long)rs.presentations, (unsigned long long)rs.textures,
                    (unsigned long long)rs.state_objects, rs.validation_errors, rs.submit_ms, rs.present_ms,
                    (unsigned long long)g_Prof.cycGxProc, (unsigned long long)g_Prof.cycWgPipe,
                    (unsigned long long)g_Prof.cycDispStat, (unsigned long long)g_Prof.cycStep,
                    (unsigned long long)g_Prof.usGxProcess, (unsigned long long)g_Prof.usSleepIdle,
                    (unsigned long long)g_Prof.usAx, (unsigned long long)g_Prof.interpSteps,
                    (unsigned long long)g_Prof.stepCalls, (unsigned long long)g_Prof.dispCalls,
                    (unsigned long long)g_Prof.axCalls);
                Log(lbuf);
                if ((nowTick - s_LastBmpTick) >= 5000ULL) {
                    s_LastBmpTick = nowTick;
                    uint64_t sb0 = ProfUs();
                    const bool saved = SaveD3d12Screenshot("native_screenshot.bmp");
                    g_Prof.usSaveBmp += ProfUs() - sb0;
                    if (saved) {
                        if (const char* envPath = std::getenv("WII_SCREENSHOT_PATH")) {
                            SaveD3d12Screenshot(envPath);
                        }
                        if (const char* shotDir = std::getenv("WII_SCREENSHOT_DIR")) {
                            char shotPath[512];
                            std::snprintf(shotPath, sizeof shotPath, "%s\\frame_%03llu.bmp", shotDir,
                                          (unsigned long long)((nowTick - s_StartTick) / 1000ULL));
                            SaveD3d12Screenshot(shotPath);
                        }
                    } else {
                        static bool s_D3d12ShotUnavailableLogged = false;
                        if (!s_D3d12ShotUnavailableLogged) {
                            s_D3d12ShotUnavailableLogged = true;
                            Log("[d3d12] Screenshot periodico non disponibile: nessun frame presentato");
                        }
                    }
                }
            } else {
                const uint8_t* xfbHost = g_Memory.GetXfbHost();
                const uint32_t fbW = g_Memory.xfbWidth;
                const uint32_t fbH = g_Memory.xfbHeight;
                if (xfbHost) {
                    if ((nowTick - s_LastBmpTick) >= 5000ULL) {
                        s_LastBmpTick = nowTick;
                        uint64_t sb0 = ProfUs();
                        SaveXfbBmp(xfbHost, "native_screenshot.bmp", fbW, fbH);
                        g_Prof.usSaveBmp += ProfUs() - sb0;
                        if (const char* envPath = std::getenv("WII_SCREENSHOT_PATH")) {
                            SaveXfbBmp(xfbHost, envPath, fbW, fbH);
                        }
                        if (const char* shotDir = std::getenv("WII_SCREENSHOT_DIR")) {
                            char shotPath[512];
                            std::snprintf(shotPath, sizeof shotPath, "%s\\cpu_%03llu.bmp", shotDir,
                                          (unsigned long long)((nowTick - s_StartTick) / 1000ULL));
                            SaveXfbBmp(xfbHost, shotPath, fbW, fbH);
                        }
                    }
                }
            }
        }
    }

    Log("[PHASE 7/9] Uscita dal main loop");
    if (g_GxD3d12Active.load(std::memory_order_acquire) && g_GxD3d12Bridge) {
        Log("[LOOP] Salvataggio screenshot finale (D3D12)...");
        if (SaveD3d12Screenshot("native_screenshot.bmp")) {
            const char* envPath = std::getenv("WII_SCREENSHOT_PATH");
            if (envPath) {
                SaveD3d12Screenshot(envPath);
            }
        } else {
            Log("[LOOP] Nessun frame D3D12 disponibile: screenshot finale saltato");
        }
        {
            // Stacca il sink prima del detach del thread guest; renderer/bridge restano vivi fino a _Exit.
            std::lock_guard lock(g_GxD3d12Bridge->mutex());
            g_Memory.gx.SetRawSink(nullptr);
        }
        g_GxD3d12Active.store(false, std::memory_order_release);
        // Non distruggere g_GxD3d12Bridge/g_GxD3d12Renderer qui: il thread guest puo' essere ancora attivo.
    } else if (g_Memory.GetXfbHost()) {
        Log("[LOOP] Salvataggio screenshot finale...");
        const uint32_t fbW = g_Memory.xfbWidth;
        const uint32_t fbH = g_Memory.xfbHeight;
        SaveXfbBmp(g_Memory.GetXfbHost(), "native_screenshot.bmp", fbW, fbH);
        const char* envPath = std::getenv("WII_SCREENSHOT_PATH");
        if (envPath) {
            SaveXfbBmp(g_Memory.GetXfbHost(), envPath, fbW, fbH);
        }
    } else {
        Log("[LOOP] Nessun XFB disponibile: screenshot finale saltato");
    }

    if (gameThread) {
        Log("[PHASE 8/9] Rilascio thread CPU (detach)");
        CloseHandle(gameThread); // Il thread termina via _Exit senza distruggere g_Memory sotto il thread CPU
    }

    Log("[PHASE 8/9] Arresto input...");
    g_Input.Shutdown();
    Log("[INPUT] Input arrestato");
    Log("[PHASE 8/9] Arresto audio...");
    g_Audio.Shutdown();
    Log("[PHASE 9/9] Chiusura completata con successo.");
    Log("[MAIN] Chiusura completata con successo.");
    std::cout.flush();
    std::_Exit(0);
}
