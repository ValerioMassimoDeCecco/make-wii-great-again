#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef _WIN32
#include <windows.h>
#include <xinput.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <atomic>
#include <thread>
#else
#include "platform_compat.hpp"
#endif
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include "wii_mouse_input.hpp"

#ifdef _WIN32
#pragma comment(lib, "xinput.lib")
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "setupapi.lib")
#endif

namespace WiiPort {

// Stato virtuale unificato di un controller Wii (Wiimote + Nunchuk)
struct VirtualWiimoteState {
    // Puntatore Infrarossi (IR Pointing su schermo, normalizzato 0.0f .. 1.0f)
    float irX = 0.5f;
    float irY = 0.5f;
    uint16_t mouseDpad = 0;

    // Tasti Wiimote
    bool btnA     = false;
    bool btnB     = false;
    bool btn1     = false;
    bool btn2     = false;
    bool btnPlus  = false;
    bool btnMinus = false;
    bool btnHome  = false;
    bool dpadUp   = false;
    bool dpadDown = false;
    bool dpadLeft = false;
    bool dpadRight= false;

    // Nunchuk (Stick analogico [-1.0f .. 1.0f] e pulsanti dorsali C, Z)
    float nunchukStickX = 0.0f;
    float nunchukStickY = 0.0f;
    bool  btnC = false;
    bool  btnZ = false;

    // Classic Controller (stick sinistro/destro [-1..1], trigger L/R [0..1], B/X/Y/L/R/ZL/ZR)
    float rightStickX = 0.0f;
    float rightStickY = 0.0f;
    float triggerL = 0.0f;
    float triggerR = 0.0f;
    bool  ccBtnB = false;
    bool  btnX = false;
    bool  btnY = false;
    bool  btnL = false;
    bool  btnR = false;
    bool  btnZL = false;
    bool  btnZR = false;

    // Dati accelerometro / inclinazione (G-Sensor)
    float accelX = 0.0f;
    float accelY = 0.0f;
    float accelZ = 1.0f; // +1G (0x99) verticale in piano a riposo (asse Z Wiimote)

    // Giroscopio MotionPlus (deg/s, sintetizzato da mouse/stick destro)
    float gyroPitch = 0.0f;
    float gyroYaw = 0.0f;
    float gyroRoll = 0.0f;

    // Accelerometro Nunchuk (G, derivato dall'inclinazione dello stick)
    float nunchukAccelX = 0.0f;
    float nunchukAccelY = 0.0f;
    float nunchukAccelZ = 1.0f;

    // Feedback Wiimote (maschera LED giocatore 1-4 e motore rumble)
    uint8_t playerLeds = 0;
    bool    rumble = false;
};

inline std::wstring FormatWiimoteWindowTitle(uint8_t leds, bool rumble) {
#ifdef _WIN32
    std::wstring title = L"Wii Game - Native Windows Port (DirectX 12) [LED: ";
#else
    std::wstring title = L"Wii Game - Native Linux Port (SDL2) [LED: ";
#endif
    for (int i = 0; i < 4; ++i) {
        title.push_back((leds & (1u << i)) ? L'\u25CF' : L'\u25CB');
    }
    title += L"]";
    if (rumble) title += L" [RUMBLE]";
    return title;
}

class InputManager {
public:
    static constexpr WORD kRumbleMotorSpeed = 0xC000u;

    VirtualWiimoteState controllerState[4];
    bool xinputChecked[4]{};
    bool xinputConnected[4]{};
    bool appliedRumble[4]{};

    bool msgKeys[256]{};
    bool msgMouseL = false;
    bool msgMouseR = false;
    bool msgMouseM = false;

    static DWORD WriteXInputRumble(uint32_t slot, bool enabled) {
#ifdef _WIN32
        XINPUT_VIBRATION vib{};
        if (enabled) {
            vib.wLeftMotorSpeed  = kRumbleMotorSpeed;
            vib.wRightMotorSpeed = kRumbleMotorSpeed;
        }
        return XInputSetState((DWORD)slot, &vib);
#else
        (void)slot; (void)enabled;
        return 1; // nessun controller XInput su Linux: input_sdl gestisce il rumble
#endif
    }

    void ApplyFeedback(uint32_t slot, bool rumble, uint8_t leds) {
        if (slot >= 4) return;
        controllerState[slot].playerLeds = leds & 0x0Fu;
        controllerState[slot].rumble = rumble;
        if (rumble == appliedRumble[slot]) return;
        if (!xinputChecked[slot] || xinputConnected[slot] || !rumble) {
            const DWORD res = WriteXInputRumble(slot, rumble);
            xinputChecked[slot] = true;
            xinputConnected[slot] = (res == ERROR_SUCCESS);
            appliedRumble[slot] = (res == ERROR_SUCCESS) ? rumble : false;
        }
    }

    void Shutdown() {
        for (uint32_t i = 0; i < 4; ++i) {
            controllerState[i].rumble = false;
            controllerState[i].playerLeds = 0;
            if (appliedRumble[i]) {
                WriteXInputRumble(i, false);
                appliedRumble[i] = false;
            }
        }
    }

#ifdef _WIN32
    // Controller PS5 DualSense via HID diretto (non e' un dispositivo XInput).
    enum : uint32_t {
        kDsA = 1u << 0, kDsB = 1u << 1, kDs1 = 1u << 2, kDs2 = 1u << 3,
        kDsPlus = 1u << 4, kDsMinus = 1u << 5, kDsHome = 1u << 6,
        kDsUp = 1u << 7, kDsDown = 1u << 8, kDsLeft = 1u << 9, kDsRight = 1u << 10,
        kDsC = 1u << 11, kDsZ = 1u << 12, kDsZL = 1u << 13, kDsZR = 1u << 14,
        kDsL = 1u << 15, kDsR = 1u << 16
    };
    std::atomic<uint32_t> dsButtons{0};
    std::atomic<int16_t> dsLx{0}, dsLy{0}, dsRx{0}, dsRy{0};
    std::atomic<uint8_t> dsL2{0}, dsR2{0};
    std::atomic<bool> dsConnected{false};
    std::atomic<bool> dsStarted{false};

    void StartDualSenseReader() {
        if (dsStarted.exchange(true)) return;
        static const GUID kHidGuid = {0x4d1e55b2, 0xf16f, 0x11cf, {0x88, 0xcb, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}};
        std::thread([this]() {
            for (;;) {
                HANDLE dev = INVALID_HANDLE_VALUE;
                HDEVINFO set = SetupDiGetClassDevsW(&kHidGuid, nullptr, nullptr,
                                                    DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
                if (set != INVALID_HANDLE_VALUE) {
                    SP_DEVICE_INTERFACE_DATA did{};
                    did.cbSize = sizeof(did);
                    for (DWORD i = 0;
                         SetupDiEnumDeviceInterfaces(set, nullptr, &kHidGuid, i, &did); ++i) {
                        DWORD need = 0;
                        SetupDiGetDeviceInterfaceDetailW(set, &did, nullptr, 0, &need, nullptr);
                        if (need == 0) continue;
                        std::vector<uint8_t> buf(need);
                        auto* det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
                        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
                        if (!SetupDiGetDeviceInterfaceDetailW(set, &did, det, need, nullptr, nullptr)) continue;
                        HANDLE h = CreateFileW(det->DevicePath, GENERIC_READ | GENERIC_WRITE,
                                               FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
                        if (h == INVALID_HANDLE_VALUE) continue;
                        HIDD_ATTRIBUTES attr{};
                        attr.Size = sizeof(attr);
                        bool ok = HidD_GetAttributes(h, &attr) &&
                                  attr.VendorID == 0x054C && (attr.ProductID == 0x0CE6 || attr.ProductID == 0x0DF2);
                        if (ok) {
                            PHIDP_PREPARSED_DATA pp = nullptr;
                            HIDP_CAPS caps{};
                            if (HidD_GetPreparsedData(h, &pp) && pp) {
                                ok = HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS &&
                                     caps.UsagePage == 0x01 && caps.Usage == 0x05;
                                HidD_FreePreparsedData(pp);
                            } else {
                                ok = false;
                            }
                        }
                        if (ok) { dev = h; break; }
                        CloseHandle(h);
                    }
                    SetupDiDestroyDeviceInfoList(set);
                }
                if (dev == INVALID_HANDLE_VALUE) {
                    Sleep(1000);
                    continue;
                }
                uint8_t report[128];
                DWORD got = 0;
                while (ReadFile(dev, report, sizeof(report), &got, nullptr) && got >= 11) {
                    const size_t id = report[0];
                    if (id != 0x01) continue; // report USB 0x01 (BT 0x31 non gestito)
                    const uint8_t dpad = report[8] & 0x0F, face = report[8] >> 4;
                    const uint8_t b2 = report[9], b3 = report[10];
                    uint32_t b = 0;
                    if (face & 0x02) b |= kDsA;
                    if (face & 0x04) b |= kDsB;
                    if (face & 0x01) b |= kDs1;
                    if (face & 0x08) b |= kDs2;
                    if (dpad == 0 || dpad == 1 || dpad == 7) b |= kDsUp;
                    if (dpad == 1 || dpad == 2 || dpad == 3) b |= kDsRight;
                    if (dpad == 3 || dpad == 4 || dpad == 5) b |= kDsDown;
                    if (dpad == 5 || dpad == 6 || dpad == 7) b |= kDsLeft;
                    if (b2 & 0x01) b |= kDsC | kDsZL;
                    if (b2 & 0x02) b |= kDsZR;
                    if ((b2 & 0x04) || report[5] > 30) b |= kDsZ;
                    if (report[5] > 128) b |= kDsL;
                    if (report[6] > 128) b |= kDsR;
                    if (b2 & 0x10) b |= kDsMinus;
                    if (b2 & 0x20) b |= kDsPlus;
                    if (b3 & 0x01) b |= kDsHome;
                    dsLx.store((int16_t)(((int)report[1] - 128) * 256), std::memory_order_relaxed);
                    dsLy.store((int16_t)((128 - (int)report[2]) * 256), std::memory_order_relaxed);
                    dsRx.store((int16_t)(((int)report[3] - 128) * 256), std::memory_order_relaxed);
                    dsRy.store((int16_t)((128 - (int)report[4]) * 256), std::memory_order_relaxed);
                    dsL2.store(report[5], std::memory_order_relaxed);
                    dsR2.store(report[6], std::memory_order_relaxed);
                    dsButtons.store(b, std::memory_order_relaxed);
                    dsConnected.store(true, std::memory_order_relaxed);
                }
                dsConnected.store(false, std::memory_order_relaxed);
                dsButtons.store(0, std::memory_order_relaxed);
                dsLx.store(0, std::memory_order_relaxed);
                dsLy.store(0, std::memory_order_relaxed);
                dsRx.store(0, std::memory_order_relaxed);
                dsRy.store(0, std::memory_order_relaxed);
                dsL2.store(0, std::memory_order_relaxed);
                dsR2.store(0, std::memory_order_relaxed);
                CloseHandle(dev);
                Sleep(500);
            }
        }).detach();
    }
#endif

    static void ResetSlotInputs(VirtualWiimoteState& s) {
        s.mouseDpad = 0;
        s.btnA = s.btnB = s.btn1 = s.btn2 = false;
        s.btnPlus = s.btnMinus = s.btnHome = false;
        s.dpadUp = s.dpadDown = s.dpadLeft = s.dpadRight = false;
        s.nunchukStickX = s.nunchukStickY = 0.0f;
        s.btnC = s.btnZ = false;
        s.rightStickX = s.rightStickY = 0.0f;
        s.triggerL = s.triggerR = 0.0f;
        s.ccBtnB = s.btnX = s.btnY = s.btnL = s.btnR = s.btnZL = s.btnZR = false;
        s.gyroPitch = s.gyroYaw = s.gyroRoll = 0.0f;
    }

    // Applica una maschera di input da script (determinismo per test di parità visiva).
    // Bit: 0=A,1=B,2=1,3=2,4=Plus,5=Minus,6=Home,7=DUp,8=DDown,9=DLeft,10=DRight,
    //      11=C,12=Z,13=ZL,14=ZR,15=X,16=Y,17=L,18=R
    static void ApplyInputMask(VirtualWiimoteState& s, uint32_t mask) {
        ResetSlotInputs(s);
        s.btnA     = (mask & (1u << 0)) != 0;
        s.btnB     = (mask & (1u << 1)) != 0;
        s.btn1     = (mask & (1u << 2)) != 0;
        s.btn2     = (mask & (1u << 3)) != 0;
        s.btnPlus  = (mask & (1u << 4)) != 0;
        s.btnMinus = (mask & (1u << 5)) != 0;
        s.btnHome  = (mask & (1u << 6)) != 0;
        s.dpadUp   = (mask & (1u << 7)) != 0;
        s.dpadDown = (mask & (1u << 8)) != 0;
        s.dpadLeft = (mask & (1u << 9)) != 0;
        s.dpadRight= (mask & (1u << 10)) != 0;
        s.btnC     = (mask & (1u << 11)) != 0;
        s.btnZ     = (mask & (1u << 12)) != 0;
        s.btnZL    = (mask & (1u << 13)) != 0;
        s.btnZR    = (mask & (1u << 14)) != 0;
        s.btnX     = (mask & (1u << 15)) != 0;
        s.btnY     = (mask & (1u << 16)) != 0;
        s.btnL     = (mask & (1u << 17)) != 0;
        s.btnR     = (mask & (1u << 18)) != 0;
    }

    // --- Input deterministico da script (WII_INPUT_SCRIPT) ---
    // Formato: una maschera esadecimale per riga (frame N = riga N).
    // Linee vuote o che iniziano con '#' vengono ignorate.
    inline static std::vector<uint32_t> s_InputScript;
    inline static size_t s_InputScriptIdx = 0;
    inline static bool s_InputScriptActive = false;

    static bool LoadInputScript(const std::string& path) {
        s_InputScript.clear();
        s_InputScriptIdx = 0;
        s_InputScriptActive = false;
        std::ifstream file(path);
        if (!file.is_open()) return false;
        std::string line;
        while (std::getline(file, line)) {
            // trim
            size_t start = line.find_first_not_of(" \t\r\n");
            if (start == std::string::npos) continue;
            if (line[start] == '#') continue;
            size_t end = line.find_last_not_of(" \t\r\n");
            line = line.substr(start, end - start + 1);
            uint32_t mask = 0;
            bool ok = true;
            for (char c : line) {
                int v;
                if (c >= '0' && c <= '9') v = c - '0';
                else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
                else { ok = false; break; }
                mask = (mask << 4) | (uint32_t)v;
            }
            if (ok) s_InputScript.push_back(mask);
        }
        s_InputScriptActive = !s_InputScript.empty();
        s_InputScriptIdx = 0;
        return s_InputScriptActive;
    }

    static bool NextInputMask(uint32_t& mask) {
        if (!s_InputScriptActive || s_InputScriptIdx >= s_InputScript.size()) return false;
        mask = s_InputScript[s_InputScriptIdx++];
        return true;
    }

    static bool IsInputScriptActive() { return s_InputScriptActive; }

    // Maschera del frame corrente; a script esaurito restituisce 0 (slot 0 neutro).
    static uint32_t NextScriptFrame() {
        uint32_t mask = 0;
        NextInputMask(mask);
        return mask;
    }

    // Accelerometro da inclinazione: asse longitudinale dal vettore (x,y) in [-1,1]^2
    static void TiltAccel(float x, float y, float& ax, float& ay, float& az) {
        ax = std::clamp(x * 0.6f, -1.0f, 1.0f);
        ay = std::clamp(y * 0.6f, -1.0f, 1.0f);
        const float rest = 1.0f - ax * ax - ay * ay;
        az = (rest > 0.001f) ? std::sqrt(rest) : 0.03f;
    }

    static float NormThumb(SHORT v) {
        return (v >= 0) ? (v / 32767.0f) : (v / 32768.0f);
    }

    // Aggiorna lo stato combinando Controller Xbox (XInput 0..3), Tastiera e Mouse di Windows (slot 0)
#ifdef _WIN32
    void Poll(HWND hwnd) {
        StartDualSenseReader();
        // 1. Controller 0..3 via XInput
        for (uint32_t slot = 0; slot < 4u; ++slot) {
            auto& s = controllerState[slot];
            ResetSlotInputs(s);

            XINPUT_STATE xstate{};
            if (XInputGetState((DWORD)slot, &xstate) == ERROR_SUCCESS) {
                const bool reconnected = !xinputConnected[slot];
                xinputChecked[slot] = true;
                xinputConnected[slot] = true;
                if (reconnected && s.rumble && !appliedRumble[slot]) {
                    if (WriteXInputRumble(slot, true) == ERROR_SUCCESS) {
                        appliedRumble[slot] = true;
                    }
                }
                const WORD buttons = xstate.Gamepad.wButtons;

                s.btnA      = (buttons & XINPUT_GAMEPAD_A) != 0;
                s.ccBtnB    = (buttons & XINPUT_GAMEPAD_B) != 0; // Stays strictly B (not RB/RT)
                s.btnB      = s.ccBtnB || (buttons & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0 || (xstate.Gamepad.bRightTrigger > 30);
                s.btn1      = (buttons & XINPUT_GAMEPAD_X) != 0;
                s.btn2      = (buttons & XINPUT_GAMEPAD_Y) != 0;
                s.btnX      = s.btn1;
                s.btnY      = s.btn2;
                s.btnPlus   = (buttons & XINPUT_GAMEPAD_START) != 0;
                s.btnMinus  = (buttons & XINPUT_GAMEPAD_BACK) != 0;
                s.btnHome   = ((buttons & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) == (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER));

                s.dpadUp    = (buttons & XINPUT_GAMEPAD_DPAD_UP) != 0;
                s.dpadDown  = (buttons & XINPUT_GAMEPAD_DPAD_DOWN) != 0;
                s.dpadLeft  = (buttons & XINPUT_GAMEPAD_DPAD_LEFT) != 0;
                s.dpadRight = (buttons & XINPUT_GAMEPAD_DPAD_RIGHT) != 0;

                // Stick sinistro -> Nunchuk / Classic / GC Stick (deadzone 12%)
                const float lx = NormThumb(xstate.Gamepad.sThumbLX);
                const float ly = NormThumb(xstate.Gamepad.sThumbLY);
                if (fabs(lx) > 0.12f) s.nunchukStickX = lx;
                if (fabs(ly) > 0.12f) s.nunchukStickY = ly;

                s.btnC     = (buttons & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
                s.btnZ     = (xstate.Gamepad.bLeftTrigger > 30);
                s.triggerL = xstate.Gamepad.bLeftTrigger / 255.0f;
                s.triggerR = xstate.Gamepad.bRightTrigger / 255.0f;
                s.btnL     = (xstate.Gamepad.bLeftTrigger > 128);
                s.btnR     = (xstate.Gamepad.bRightTrigger > 128);
                s.btnZL    = (buttons & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
                s.btnZR    = (buttons & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0;

                // Stick destro -> Classic / GC C-Stick (deadzone 15%) e IR opzionale su slot 0
                const float rx = NormThumb(xstate.Gamepad.sThumbRX);
                const float ry = NormThumb(xstate.Gamepad.sThumbRY);
                if (fabs(rx) > 0.15f) s.rightStickX = rx;
                if (fabs(ry) > 0.15f) s.rightStickY = ry;
                if (slot == 0u && (fabs(rx) > 0.2f || fabs(ry) > 0.2f)) {
                    s.irX += rx * 0.02f;
                    s.irY -= ry * 0.02f;
                }

                // Giroscopio sintetico dallo stick destro + accelerometro da inclinazione
                s.gyroRoll = s.rightStickX * 300.0f;
                s.gyroPitch = s.rightStickY * 300.0f;
                s.gyroYaw = -s.rightStickX * 200.0f;
                TiltAccel(s.rightStickX, s.rightStickY, s.accelX, s.accelY, s.accelZ);
                TiltAccel(s.nunchukStickX, s.nunchukStickY, s.nunchukAccelX, s.nunchukAccelY, s.nunchukAccelZ);
            } else {
                xinputChecked[slot] = true;
                xinputConnected[slot] = false;
                appliedRumble[slot] = false;
            }
        }

        auto& st = controllerState[0];

        // Input deterministico da script (sovrascrive tastiera/mouse per slot 0).
        // Ogni chiamata avanza di un frame: riga N = stato del frame N; esaurito
        // lo script lo slot 0 resta neutro (mai tastiera/mouse reali).
        // shakeX/shakeY sono usati sia dal mouse (solo se non-script) sia dall'accelerometro
        // (sempre): dichiarati qui fuori dall'if/else per essere visibili in entrambi i rami.
        static float shakeX = 0.0f, shakeY = 0.0f;

        if (IsInputScriptActive()) {
            ApplyInputMask(st, NextScriptFrame());
        } else {
        // 2. Tastiera (quando la finestra ha il focus o tramite messaggi finestra)
        const bool hasFocus = (hwnd == nullptr) || (GetForegroundWindow() == hwnd);
        auto keyDown = [&](int vk) -> bool {
            if (vk >= 0 && vk < 256 && msgKeys[vk]) return true;
            return hasFocus && ((GetAsyncKeyState(vk) & 0x8000) != 0);
        };

        if (keyDown(VK_RETURN) || keyDown(VK_SPACE) || keyDown('K')) st.btnA = true;
        if (keyDown(VK_BACK) || keyDown(VK_RSHIFT) || keyDown('L') || keyDown('B')) { st.btnB = true; st.ccBtnB = true; }
        if (keyDown('Q') || keyDown('U') || keyDown('1')) { st.btn1 = true; st.btnX = true; }
        if (keyDown('E') || keyDown('I') || keyDown('2')) { st.btn2 = true; st.btnY = true; }
        if (keyDown('P') || keyDown('M') || keyDown(VK_F1)) st.btnPlus = true;
        if (keyDown(VK_TAB)) st.btnMinus = true;
        if (keyDown(VK_ESCAPE) || keyDown('H')) st.btnHome = true;

        if (keyDown(VK_UP))    st.dpadUp = true;
        if (keyDown(VK_DOWN))  st.dpadDown = true;
        if (keyDown(VK_LEFT))  st.dpadLeft = true;
        if (keyDown(VK_RIGHT)) st.dpadRight = true;

        if (keyDown('A')) st.nunchukStickX = -1.0f;
        if (keyDown('D')) st.nunchukStickX =  1.0f;
        if (keyDown('W')) st.nunchukStickY =  1.0f;
        if (keyDown('S')) st.nunchukStickY = -1.0f;

        if (keyDown(VK_NUMPAD4)) st.rightStickX = -1.0f;
        if (keyDown(VK_NUMPAD6)) st.rightStickX =  1.0f;
        if (keyDown(VK_NUMPAD8)) st.rightStickY =  1.0f;
        if (keyDown(VK_NUMPAD2)) st.rightStickY = -1.0f;

        if (keyDown(VK_LSHIFT) || keyDown('C')) { st.btnC = true; st.btnL = true; if (st.triggerL < 1.0f) st.triggerL = 1.0f; }
        if (keyDown(VK_CONTROL) || keyDown('Z')) { st.btnZ = true; st.btnR = true; if (st.triggerR < 1.0f) st.triggerR = 1.0f; }
        if (keyDown('R')) st.btnZL = true;
        if (keyDown('F')) st.btnZR = true;

        // 3. Mouse di Windows per il puntamento di precisione IR (solo se mosso/cliccato) + Click A/B
        static LONG prevMouseX = LONG_MIN, prevMouseY = LONG_MIN;
        static float prevMxF = 0.5f, prevMyF = 0.5f;
        POINT mousePos;
        bool mouseInside = false;
        if (hwnd && GetCursorPos(&mousePos) && ScreenToClient(hwnd, &mousePos)) {
            RECT rect;
            GetClientRect(hwnd, &rect);
            if (rect.right > 0 && rect.bottom > 0) {
                float mx = (float)mousePos.x / (float)rect.right;
                float my = (float)mousePos.y / (float)rect.bottom;

                if (mx >= 0.0f && mx <= 1.0f && my >= 0.0f && my <= 1.0f) {
                    mouseInside = true;
                    if (hasFocus) st.mouseDpad = MouseDpadButtons(mx, my);
                    if (prevMouseX == LONG_MIN) {
                        prevMouseX = mousePos.x;
                        prevMouseY = mousePos.y;
                    } else if (mousePos.x != prevMouseX || mousePos.y != prevMouseY ||
                               msgMouseL || msgMouseR) {
                        prevMouseX = mousePos.x;
                        prevMouseY = mousePos.y;
                        st.irX = mx;
                        st.irY = my;
                        // Velocita' del mouse -> gyro MotionPlus sintetico + impulso di shake
                        const float dx = mx - prevMxF;
                        const float dy = my - prevMyF;
                        st.gyroYaw = std::clamp(-dx * 1200.0f, -900.0f, 900.0f);
                        st.gyroPitch = std::clamp(dy * 1200.0f, -900.0f, 900.0f);
                        st.gyroRoll = std::clamp(-dx * 600.0f, -600.0f, 600.0f);
                        const float speed = std::sqrt(dx * dx + dy * dy);
                        if (speed > 0.06f) {
                            shakeX = std::clamp(dx * 6.0f, -1.5f, 1.5f);
                            shakeY = std::clamp(-dy * 6.0f, -1.5f, 1.5f);
                        }
                        prevMxF = mx;
                        prevMyF = my;
                    }
                } else {
                    prevMouseX = mousePos.x;
                    prevMouseY = mousePos.y;
                }
            }
        }
        if (msgMouseL || (hasFocus && mouseInside && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0)) st.btnA = true;
        if (msgMouseR || (hasFocus && mouseInside && (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0)) { st.btnB = true; st.ccBtnB = true; }
        if (msgMouseM || (hasFocus && mouseInside && (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0)) st.btnPlus = true;
        if (hasFocus && mouseInside && (GetAsyncKeyState(VK_XBUTTON1) & 0x8000) != 0) st.btnZ = true;
        if (hasFocus && mouseInside && (GetAsyncKeyState(VK_XBUTTON2) & 0x8000) != 0) st.btnC = true;

        // 4. PS5 DualSense via HID (stesso mapping di XInput)
        if (dsConnected.load(std::memory_order_relaxed)) {
            const uint32_t b = dsButtons.load(std::memory_order_relaxed);
            const uint8_t l2 = dsL2.load(std::memory_order_relaxed);
            const uint8_t r2 = dsR2.load(std::memory_order_relaxed);
            if (b & kDsA) st.btnA = true;
            if (b & kDsB) st.ccBtnB = true;
            if ((b & (kDsB | kDsZR)) || r2 > 30) st.btnB = true;
            if (b & kDs1) { st.btn1 = true; st.btnX = true; }
            if (b & kDs2) { st.btn2 = true; st.btnY = true; }
            if (b & kDsPlus) st.btnPlus = true;
            if (b & kDsMinus) st.btnMinus = true;
            if (b & kDsHome) st.btnHome = true;
            if (b & kDsUp) st.dpadUp = true;
            if (b & kDsDown) st.dpadDown = true;
            if (b & kDsLeft) st.dpadLeft = true;
            if (b & kDsRight) st.dpadRight = true;

            const float lx = NormThumb(dsLx.load(std::memory_order_relaxed));
            const float ly = NormThumb(dsLy.load(std::memory_order_relaxed));
            if (fabs(lx) > 0.12f) st.nunchukStickX = lx;
            if (fabs(ly) > 0.12f) st.nunchukStickY = ly;

            if (b & kDsC) st.btnC = true;
            if (b & kDsZ) st.btnZ = true;
            st.triggerL = std::max(st.triggerL, l2 / 255.0f);
            st.triggerR = std::max(st.triggerR, r2 / 255.0f);
            if (b & kDsL) st.btnL = true;
            if (b & kDsR) st.btnR = true;
            if (b & kDsZL) st.btnZL = true;
            if (b & kDsZR) st.btnZR = true;

            const float rx = NormThumb(dsRx.load(std::memory_order_relaxed));
            const float ry = NormThumb(dsRy.load(std::memory_order_relaxed));
            if (fabs(rx) > 0.15f) st.rightStickX = rx;
            if (fabs(ry) > 0.15f) st.rightStickY = ry;
        }
        }

        // Accelerometro slot 0: inclinazione dalla posizione IR (mouse/stick destro) +
        // impulso di shake decadente; il gyro da mouse (se presente) ha precedenza sullo stick.
        {
            float ax, ay, az;
            TiltAccel((0.5f - st.irX) * 1.4f, (st.irY - 0.5f) * 1.4f, ax, ay, az);
            shakeX *= 0.75f;
            shakeY *= 0.75f;
            st.accelX = std::clamp(ax + shakeX, -2.0f, 2.0f);
            st.accelY = std::clamp(ay + shakeY, -2.0f, 2.0f);
            st.accelZ = std::max(0.0f, az - std::fabs(shakeX) * 0.2f);
            TiltAccel(st.nunchukStickX, st.nunchukStickY, st.nunchukAccelX, st.nunchukAccelY, st.nunchukAccelZ);
        }

        // Clamp del puntatore su schermo [0.0f, 1.0f] e stick
        if (st.nunchukStickX < -1.0f) st.nunchukStickX = -1.0f;
        if (st.nunchukStickX >  1.0f) st.nunchukStickX =  1.0f;
        if (st.nunchukStickY < -1.0f) st.nunchukStickY = -1.0f;
        if (st.nunchukStickY >  1.0f) st.nunchukStickY =  1.0f;
        if (st.rightStickX < -1.0f) st.rightStickX = -1.0f;
        if (st.rightStickX >  1.0f) st.rightStickX =  1.0f;
        if (st.rightStickY < -1.0f) st.rightStickY = -1.0f;
        if (st.rightStickY >  1.0f) st.rightStickY =  1.0f;
        if (st.triggerL < 0.0f) st.triggerL = 0.0f;
        if (st.triggerL > 1.0f) st.triggerL = 1.0f;
        if (st.triggerR < 0.0f) st.triggerR = 0.0f;
        if (st.triggerR > 1.0f) st.triggerR = 1.0f;
        if (st.irX < 0.0f) st.irX = 0.0f;
        if (st.irX > 1.0f) st.irX = 1.0f;
        if (st.irY < 0.0f) st.irY = 0.0f;
        if (st.irY > 1.0f) st.irY = 1.0f;
    }
#else
    // Fallback senza XInput/SDL per i test core; il runtime Linux usa SdlInputManager.
    void Poll(void* hwnd = nullptr) {
        (void)hwnd;
        for (uint32_t slot = 0; slot < 4u; ++slot) {
            auto& s = controllerState[slot];
            ResetSlotInputs(s);
            xinputConnected[slot] = false;
            appliedRumble[slot] = false;
        }
        auto& st = controllerState[0];
        if (IsInputScriptActive()) {
            ApplyInputMask(st, NextScriptFrame());
        } else {
        auto keyDown = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
        if (keyDown(VK_RETURN) || keyDown(VK_SPACE) || keyDown('K')) st.btnA = true;
        if (keyDown(VK_BACK) || keyDown(VK_RSHIFT) || keyDown('L') || keyDown('B')) { st.btnB = true; st.ccBtnB = true; }
        if (keyDown('Q') || keyDown('U') || keyDown('1')) { st.btn1 = true; st.btnX = true; }
        if (keyDown('E') || keyDown('I') || keyDown('2')) { st.btn2 = true; st.btnY = true; }
        if (keyDown('P') || keyDown('M') || keyDown(VK_F1)) st.btnPlus = true;
        if (keyDown(VK_TAB)) st.btnMinus = true;
        if (keyDown(VK_ESCAPE) || keyDown('H')) st.btnHome = true;
        if (keyDown(VK_UP)) st.dpadUp = true;
        if (keyDown(VK_DOWN)) st.dpadDown = true;
        if (keyDown(VK_LEFT)) st.dpadLeft = true;
        if (keyDown(VK_RIGHT)) st.dpadRight = true;
        if (keyDown('A')) st.nunchukStickX = -1.0f;
        if (keyDown('D')) st.nunchukStickX = 1.0f;
        if (keyDown('W')) st.nunchukStickY = 1.0f;
        if (keyDown('S')) st.nunchukStickY = -1.0f;
        if (keyDown(VK_LSHIFT) || keyDown('C')) { st.btnC = true; st.btnL = true; st.triggerL = 1.0f; }
        if (keyDown(VK_CONTROL) || keyDown('Z')) { st.btnZ = true; st.btnR = true; st.triggerR = 1.0f; }
        }
    }
#endif
};

} // namespace WiiPort
