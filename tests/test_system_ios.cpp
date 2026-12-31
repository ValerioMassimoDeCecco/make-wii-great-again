// Regression test per le funzioni di sistema Wii completate:
// MotionPlus (registri/report/passthrough), /dev/sdio, socket SO (/dev/net/ip/top),
// KD (/dev/net/kd/request), registri VI (formato -> refresh/altezza).

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "wii_runtime.hpp"
#include "config_manager.hpp"

namespace WiiPort {
GameConfig g_Config;
NativeWiiRuntime g_Memory;
PPCContext g_GameContext;
}

using namespace WiiPort;

#define CHECK(expr) do { \
    if (!(expr)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        std::exit(1); \
    } \
} while (0)

namespace {

uint32_t Rd32(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, 4);
    return WII_BYTESWAP32(v);
}
void Wr32(uint8_t* p, uint32_t v) {
    uint32_t b = WII_BYTESWAP32(v);
    std::memcpy(p, &b, 4);
}

std::vector<uint8_t> MakeAclHidOut(uint16_t cid, uint8_t hdr, uint8_t repId, const std::vector<uint8_t>& payload) {
    const uint16_t l2len = (uint16_t)(2u + payload.size());
    const uint16_t aclLen = (uint16_t)(4u + l2len);
    std::vector<uint8_t> pkt;
    pkt.reserve(8u + l2len);
    pkt.push_back(0x00);
    pkt.push_back(0x21);
    pkt.push_back((uint8_t)(aclLen & 0xFFu));
    pkt.push_back((uint8_t)(aclLen >> 8));
    pkt.push_back((uint8_t)(l2len & 0xFFu));
    pkt.push_back((uint8_t)(l2len >> 8));
    pkt.push_back((uint8_t)(cid & 0xFFu));
    pkt.push_back((uint8_t)(cid >> 8));
    pkt.push_back(hdr);
    pkt.push_back(repId);
    pkt.insert(pkt.end(), payload.begin(), payload.end());
    return pkt;
}

void TestMotionPlus() {
    DeviceUsbBt bt;
    bt.aclConnected = true;
    bt.intrDcid = 0x0041;
    bt.intrOpen = true;
    WiiBtPadInput pad{};
    pad.gyroYaw = 100.0f; // fast mode (>60 deg/s)

    // ID MotionPlus a 0xA600FA prima dell'attivazione
    auto rdId = MakeAclHidOut(0x0041, 0xA2, 0x17, {0x04, 0xA6, 0x00, 0xFA, 0x00, 0x06});
    bt.aclInQueue.clear();
    bt.HandleAclOut(rdId.data(), (uint32_t)rdId.size(), pad);
    CHECK(!bt.aclInQueue.empty());
    const auto& idPkt = bt.aclInQueue.back();
    CHECK(idPkt.size() >= 21u && idPkt[15] == 0x00 && idPkt[16] == 0x00 && idPkt[17] == 0xA6 &&
          idPkt[18] == 0x20 && idPkt[19] == 0x00 && idPkt[20] == 0x05);

    // Calibration: primo byte noto a 0xA60020
    auto rdCal = MakeAclHidOut(0x0041, 0xA2, 0x17, {0x04, 0xA6, 0x00, 0x20, 0x00, 0x01});
    bt.aclInQueue.clear();
    bt.HandleAclOut(rdCal.data(), (uint32_t)rdCal.size(), pad);
    CHECK(!bt.aclInQueue.empty() && bt.aclInQueue.back()[15] == 0x78);

    // Attivazione: 0x04 -> 0xA600FE
    auto wrAct = MakeAclHidOut(0x0041, 0xA2, 0x16, {0x00, 0xA6, 0x00, 0xFE, 0x01, 0x04});
    bt.HandleAclOut(wrAct.data(), (uint32_t)wrAct.size(), pad);
    CHECK(bt.mpMode == 4);

    // 0xA400FA ora riporta l'ID MotionPlus attivo
    auto rdAct = MakeAclHidOut(0x0041, 0xA2, 0x17, {0x04, 0xA4, 0x00, 0xFA, 0x00, 0x06});
    bt.aclInQueue.clear();
    bt.HandleAclOut(rdAct.data(), (uint32_t)rdAct.size(), pad);
    const auto& actPkt = bt.aclInQueue.back();
    CHECK(actPkt.size() >= 21u && actPkt[17] == 0xA4 && actPkt[19] == 0x04 && actPkt[20] == 0x05);

    // Lettura 0xA600xx da attivato: errore HID 0x07
    bt.aclInQueue.clear();
    bt.HandleAclOut(rdId.data(), (uint32_t)rdId.size(), pad);
    CHECK(!bt.aclInQueue.empty() && (bt.aclInQueue.back()[12] & 0x0Fu) == 0x07u);

    // Report periodico 0x32 con dati gyro (yaw 100 deg/s -> raw 8366 = 0x20AE)
    bt.reportMode = 0x32;
    bt.aclInQueue.clear();
    bt.PushPeriodicInputReport(pad);
    const auto& rep = bt.aclInQueue.back();
    CHECK(rep.size() == 20u);
    CHECK(rep[12] == 0xAE);        // yaw LSB
    CHECK(rep[15] == 0x81);        // yaw MSB<<2 | pitchSlow
    CHECK(rep[13] == 0x7F && rep[16] == 0x7F); // roll a riposo 8063 + slow/connected
    CHECK(rep[14] == 0x7F && rep[17] == 0x7E); // pitch a riposo

    // Tasto A (WPAD 0x0800) nei byte 2/3 del report HID (dopo header ACL+L2CAP di 8 byte)
    pad.buttons = 0x0800;
    bt.aclInQueue.clear();
    bt.PushPeriodicInputReport(pad);
    CHECK(bt.aclInQueue.back()[10] == 0x00 && bt.aclInQueue.back()[11] == 0x08);
    pad.buttons = 0;

    // Disattivazione: 0x55 -> 0xA400F0
    auto wrDeact = MakeAclHidOut(0x0041, 0xA2, 0x16, {0x04, 0xA4, 0x00, 0xF0, 0x01, 0x55});
    bt.HandleAclOut(wrDeact.data(), (uint32_t)wrDeact.size(), pad);
    CHECK(bt.mpMode == 0);

    // Passthrough Nunchuk (mode 5): push alternati MP / Nunchuk modificato
    pad.nunchukAccelX = 0.0f; pad.nunchukAccelY = 0.0f; pad.nunchukAccelZ = 1.0f;
    auto wrPt = MakeAclHidOut(0x0041, 0xA2, 0x16, {0x00, 0xA6, 0x00, 0xFE, 0x01, 0x05});
    bt.HandleAclOut(wrPt.data(), (uint32_t)wrPt.size(), pad);
    CHECK(bt.mpMode == 5);
    bt.aclInQueue.clear();
    bt.PushPeriodicInputReport(pad);
    CHECK((bt.aclInQueue.back()[17] & 0x02u) != 0); // MP: byte5 bit1 = 1
    bt.aclInQueue.clear();
    bt.PushPeriodicInputReport(pad);
    const auto& ptRep = bt.aclInQueue.back();
    CHECK((ptRep[17] & 0x02u) == 0);   // dati estensione: bit1 = 0
    CHECK(ptRep[14] == 0x80);          // AX>>2 (512)
    CHECK((ptRep[16] & 0x01u) == 1);   // extension connected

    // Accelerometro Nunchuk normale (mode 0): byte da nunchukAccel*
    bt.mpMode = 0;
    pad.nunchukAccelX = 0.5f; pad.nunchukAccelY = -0.5f; pad.nunchukAccelZ = 0.707f;
    bt.aclInQueue.clear();
    bt.PushPeriodicInputReport(pad);
    const auto& nRep = bt.aclInQueue.back();
    CHECK(nRep[14] == 154); // 128 + round(0.5*51)
    CHECK(nRep[15] == 102); // 128 - 26
    CHECK(nRep[16] == 164); // 128 + round(0.707*51)
    std::printf("ok: MotionPlus + Nunchuk accel\n");
}

void TestSdio() {
    const std::string path = "test_sd.img";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    DeviceSdio sd;
    sd.imagePath = path;
    CHECK(sd.Open("", 0) == 0 && sd.inserted);

    uint8_t out[16]{};
    CHECK(sd.IOCtl(0, 0x0B, nullptr, 0, out, 4) == 0); // GETSTATUS
    CHECK(Rd32(out) == (1u | 0x10000u));

    // WRITEHCR/READHCR clock control: val|2 (stable bit)
    uint8_t inb[20]{};
    Wr32(inb + 0, 0x2C);
    Wr32(inb + 16, 1);
    CHECK(sd.IOCtl(0, 0x01, inb, 20, nullptr, 0) == 0);
    uint8_t rin[4]{};
    Wr32(rin, 0x2C);
    uint8_t rout[4]{};
    CHECK(sd.IOCtl(0, 0x02, rin, 4, rout, 4) == 0 && Rd32(rout) == 3u);

    // Pattern al settore 1, poi lettura CMD18
    uint8_t pat[512];
    for (int i = 0; i < 512; ++i) pat[i] = (uint8_t)(i & 0xFF);
    CHECK(std::fseek(sd.card, 512, SEEK_SET) == 0);
    CHECK(std::fwrite(pat, 1, 512, sd.card) == 512);

    uint8_t cmd[36]{};
    uint8_t resp[16]{};
    Wr32(cmd + 0, 18);           // READ_MULTIPLE_BLOCK
    Wr32(cmd + 12, 512);         // arg = byte address (SDSC)
    Wr32(cmd + 16, 1);           // blocks
    Wr32(cmd + 20, 512);         // bsize
    uint8_t rw[512]{};
    CHECK(sd.IOCtlV(0, 7, 2, 1, {cmd, rw, resp}, {36, 512, 16}) == 0);
    CHECK(Rd32(resp) == 0x900u);
    CHECK(std::memcmp(rw, pat, 512) == 0);

    // Scrittura CMD25 al settore 2 e rilettura
    uint8_t pat2[512];
    for (int i = 0; i < 512; ++i) pat2[i] = (uint8_t)(0xFF - (i & 0xFF));
    Wr32(cmd + 0, 25);           // WRITE_MULTIPLE_BLOCK
    Wr32(cmd + 12, 1024);
    CHECK(sd.IOCtlV(0, 7, 2, 1, {cmd, pat2, resp}, {36, 512, 16}) == 0);
    Wr32(cmd + 0, 18);
    Wr32(cmd + 12, 1024);
    uint8_t rw2[512]{};
    CHECK(sd.IOCtlV(0, 7, 2, 1, {cmd, rw2, resp}, {36, 512, 16}) == 0);
    CHECK(std::memcmp(rw2, pat2, 512) == 0);

    // SEND_CSD: prima word (offset 12) = 0x000007F0 (CSDv1)
    Wr32(cmd + 0, 9);
    std::memset(resp, 0, sizeof(resp));
    CHECK(sd.IOCtlV(0, 7, 1, 1, {cmd, resp}, {36, 16}) == 0);
    CHECK(Rd32(resp + 12) == 0x000007F0u);

    // GETOCR: bit busy = 1
    CHECK(sd.IOCtl(0, 0x0C, nullptr, 0, out, 4) == 0 && (Rd32(out) & 0x80000000u) != 0);

    CHECK(sd.Close(0) == 0);
    std::filesystem::remove(path, ec);
    std::printf("ok: SDIO\n");
}

void TestNet() {
    DeviceNetIPTop net;
    uint8_t in[32]{};
    uint8_t out[64]{};

    // UDP socket + bind porta effimera su loopback
    Wr32(in + 0, 2); Wr32(in + 4, 2); Wr32(in + 8, 0);
    int32_t fdUdp = net.IOCtl(0, 15, in, 12, nullptr, 0);
    CHECK(fdUdp == 0);
    std::memset(in, 0, sizeof(in));
    Wr32(in + 0, (uint32_t)fdUdp);
    in[8] = 8; in[9] = 2; in[12] = 127; in[13] = 0; in[14] = 0; in[15] = 1;
    CHECK(net.IOCtl(0, 2, in, 16, nullptr, 0) == 0);
    std::memset(out, 0, sizeof(out));
    Wr32(in + 0, (uint32_t)fdUdp);
    CHECK(net.IOCtl(0, 7, in, 4, out, sizeof(out)) == 0);
    uint16_t port = (uint16_t)((out[2] << 8) | out[3]);
    CHECK(port != 0);

    // SENDTO verso se stesso, poi RECVFROM
    uint8_t data[5] = {'h', 'e', 'l', 'l', 'o'};
    uint8_t param[20]{};
    Wr32(param + 0, (uint32_t)fdUdp);
    Wr32(param + 8, 1); // has_destaddr
    param[12] = 8; param[13] = 2; param[14] = out[2]; param[15] = out[3];
    param[16] = 127; param[17] = 0; param[18] = 0; param[19] = 1;
    CHECK(net.IOCtlV(0, 13, 2, 0, {data, param}, {5, 20}) == 5);

    uint8_t spar[8]{};
    Wr32(spar + 0, (uint32_t)fdUdp);
    uint8_t rbuf[64]{};
    uint8_t abuf[8]{};
    int32_t r = net.IOCtlV(0, 12, 1, 2, {spar, rbuf, abuf}, {8, 64, 8});
    CHECK(r == 5 && std::memcmp(rbuf, "hello", 5) == 0);
    CHECK(abuf[1] == 2 && abuf[4] == 127);

    // INETPTON / INETNTOP
    char ipstr[] = "127.0.0.1";
    uint8_t ob[16]{};
    CHECK(net.IOCtl(0, 22, (uint8_t*)ipstr, sizeof(ipstr) - 1, ob, sizeof(ob)) == 1);
    CHECK(ob[4] == 127 && ob[7] == 1);
    uint8_t ib[16]{};
    ib[8] = 192; ib[9] = 168; ib[10] = 0; ib[11] = 7;
    char ob2[16]{};
    net.IOCtl(0, 23, ib, 12, (uint8_t*)ob2, sizeof(ob2));
    CHECK(std::string(ob2) == "192.168.0.7");

    // GETHOSTID non nullo
    CHECK(net.IOCtl(0, 16, nullptr, 0, nullptr, 0) != 0);

    // GETINTERFACEOPT link state = 1
    uint8_t gi[8]{};
    Wr32(gi + 0, 0xFFFE);
    Wr32(gi + 4, 0x1005);
    uint8_t lv[4]{};
    CHECK(net.IOCtlV(0, 28, 1, 1, {gi, lv}, {8, 4}) == 0 && Rd32(lv) == 1u);

    // GETHOSTBYNAME localhost (layout guest a 0x80002000)
    net.ioctlOutGuestAddr = 0x80002000;
    uint8_t hb[0x460]{};
    CHECK(net.IOCtl(0, 17, (const uint8_t*)"localhost", 10, hb, sizeof(hb)) == 0);
    CHECK(Rd32(hb + 0) == 0x80002000u + 0x10u);
    CHECK(hb[0x10] != 0); // h_name presente (il contenuto esatto varia per resolver/host)
    CHECK(hb[0x110] == 127 && hb[0x111] == 0 && hb[0x112] == 0 && hb[0x113] == 1); // 127.0.0.1

    // GETADDRINFO localhost
    net.ioctlvGuestAddrs = {0x80000000u, 0x80000100u, 0x80001000u};
    uint8_t abuf2[0x1000]{};
    char svc[] = "80";
    CHECK(net.IOCtlV(0, 24, 2, 1, {(uint8_t*)"localhost", (uint8_t*)svc, abuf2}, {10, 3, sizeof(abuf2)}) == 0);
    CHECK(Rd32(abuf2 + 4) != 0); // family della prima voce

    // FCNTL non-blocking, poi CLOSE e riuso fd
    std::memset(in, 0, sizeof(in));
    Wr32(in + 0, (uint32_t)fdUdp); Wr32(in + 4, 4); Wr32(in + 8, 4);
    CHECK(net.IOCtl(0, 5, in, 12, nullptr, 0) == 0);
    Wr32(in + 4, 3); Wr32(in + 8, 0);
    CHECK(net.IOCtl(0, 5, in, 12, nullptr, 0) == 4);
    Wr32(in + 0, (uint32_t)fdUdp);
    CHECK(net.IOCtl(0, 3, in, 4, nullptr, 0) == 0);
    Wr32(in + 0, 2); Wr32(in + 4, 1); Wr32(in + 8, 0);
    CHECK(net.IOCtl(0, 15, in, 12, nullptr, 0) == fdUdp);
    net.CleanSockets();
    std::printf("ok: SO sockets + KD\n");
}

void TestKd() {
    DeviceNetKd kd;
    uint8_t out[32]{};
    CHECK(kd.IOCtl(0, 0x06, nullptr, 0, out, sizeof(out)) == 0); // STARTUP_SOCKET
    CHECK(Rd32(out) == 0u);
    std::memset(out, 0, sizeof(out));
    CHECK(kd.IOCtl(0, 0x0F, nullptr, 0, out, sizeof(out)) == 0); // GENERATED_USER_ID
    uint64_t uid = ((uint64_t)Rd32(out + 4) << 32) | Rd32(out + 8);
    CHECK(uid != 0 && Rd32(out + 12) == 1u);
    CHECK(kd.IOCtl(0, 0x04, nullptr, 0, out, 12) == 0);           // GET_TIME_TRIGGERS
    uint8_t smallBuf[4]{};
    CHECK(kd.IOCtl(0, 0x04, nullptr, 0, smallBuf, 4) == -4);

    // GENERATED di nuovo: WC24_ERR_ID_GENERATED (-35), stage resta 1
    std::memset(out, 0, sizeof(out));
    CHECK(kd.IOCtl(0, 0x0F, nullptr, 0, out, sizeof(out)) == 0);
    CHECK(Rd32(out) == (uint32_t)-35 && Rd32(out + 12) == 1u);
    // REGISTER: OK (path default-ID) con out+4 azzerato, stage 2
    std::memset(out, 0, sizeof(out));
    CHECK(kd.IOCtl(0, 0x10, nullptr, 0, out, sizeof(out)) == 0);
    CHECK(Rd32(out) == 0u && Rd32(out + 4) == 0u);
    // REGISTER di nuovo: WC24_ERR_ID_REGISTERED (-36)
    CHECK(kd.IOCtl(0, 0x10, nullptr, 0, out, sizeof(out)) == 0);
    CHECK(Rd32(out) == (uint32_t)-36);
    // GENERATED dopo registrazione: -36, stage 2
    CHECK(kd.IOCtl(0, 0x0F, nullptr, 0, out, sizeof(out)) == 0);
    CHECK(Rd32(out) == (uint32_t)-36 && Rd32(out + 12) == 2u);
    // CHECK_MAIL: WC24_ERR_BROKEN (-14) nel buffer, IPC SUCCESS
    std::memset(out, 0, sizeof(out));
    CHECK(kd.IOCtl(0, 0x0A, nullptr, 0, out, sizeof(out)) == 0 && Rd32(out) == (uint32_t)-14);
    // SEND_MAIL: WC24_ERR_SERVER (-32)
    CHECK(kd.IOCtl(0, 0x0B, nullptr, 0, out, sizeof(out)) == 0 && Rd32(out) == (uint32_t)-32);
    // DOWNLOAD_NOW_EX: WC24_ERR_BROKEN (-14) senza DL list
    CHECK(kd.IOCtl(0, 0x0E, nullptr, 0, out, sizeof(out)) == 0 && Rd32(out) == (uint32_t)-14);
    // RECEIVE_MAIL: SUCCESS senza write (sentinel intatto, come Dolphin)
    out[0] = 0xAA;
    CHECK(kd.IOCtl(0, 0x0C, nullptr, 0, out, sizeof(out)) == 0 && out[0] == 0xAA);
    std::printf("ok: KD\n");
}

void TestVi() {
    auto& rt = g_Memory;
    rt.HandleMMIO_Write(0xCC002002, (1u << 8) | 1u, 2); // FMT=PAL(1), ENB=1
    CHECK(rt.viRefreshHz == 50u && rt.viBeamLines == 625u && rt.xfbHeight == 576u);
    CHECK(rt.HandleMMIO_Read(0xCC00206E, 2) == 1u); // DTV_STATUS: component collegato
    rt.HandleMMIO_Write(0xCC002002, 1u, 2);        // FMT=NTSC(0)
    CHECK(rt.viRefreshHz == 60u && rt.viBeamLines == 525u && rt.xfbHeight == 480u);
    std::printf("ok: VI\n");
}

} // namespace

void TestUsbOh0() {
    DeviceUsbOh0 oh0;
    oh0.pollKeyboard = []() -> std::array<uint8_t, 8> { return {0x02, 0, 0x04, 0x05, 0, 0, 0, 0}; };

    // GETDEVLIST (root): in0=max count, in1=interface class, out0=count, out1=entries
    uint8_t maxB = 4, clsB = 3, cntB = 0;
    uint8_t entries[32]{};
    CHECK(oh0.IOCtlV(0, 12, 2, 2, {&maxB, &clsB, &cntB, entries}, {1, 1, 1, 32}) == 0);
    CHECK(cntB == 1);
    CHECK(SysRd16(entries + 4) == VirtualUsbKeyboard::VID && SysRd16(entries + 6) == VirtualUsbKeyboard::PID);
    clsB = 8;
    cntB = 0xFF;
    CHECK(oh0.IOCtlV(0, 12, 2, 2, {&maxB, &clsB, &cntB, entries}, {1, 1, 1, 32}) == 0);
    CHECK(cntB == 0);

    // GETRHDESCA
    uint8_t rh[4]{};
    CHECK(oh0.IOCtl(0, 15, nullptr, 0, rh, 4) == 0 && Rd32(rh) == 0x02000302u);

    // Open per-device
    CHECK(oh0.Open("/dev/usb/oh0/057e/0337", 0) == 0);
    CHECK(oh0.Open("/dev/usb/oh0/1234/5678", 0) == -2);
    oh0.BindHandle(7, "/dev/usb/oh0/057e/0337");

    // CTRLMSG GET_DESCRIPTOR device (type 1)
    uint8_t rt = 0x80, rq = 6;
    uint8_t valB[2], idxB[2]{}, lenB[2];
    SysWr16(valB, 0x0100);
    SysWr16(lenB, 18);
    uint8_t desc[64]{};
    int32_t r = oh0.IOCtlV(7, 0, 5, 1, {&rt, &rq, valB, idxB, lenB, desc}, {1, 1, 2, 2, 2, 64});
    CHECK(r == 18 && desc[0] == 0x12 && desc[1] == 0x01 && desc[8] == 0x7E && desc[9] == 0x05);

    // GET_DESCRIPTOR config (type 2)
    SysWr16(valB, 0x0200);
    SysWr16(lenB, 41);
    std::memset(desc, 0, sizeof(desc));
    r = oh0.IOCtlV(7, 0, 5, 1, {&rt, &rq, valB, idxB, lenB, desc}, {1, 1, 2, 2, 2, 64});
    CHECK(r == 41 && desc[0] == 9 && desc[1] == 2);

    // INTRMSG IN (endpoint 0x81): report tastiera dal callback
    uint8_t ep = 0x81;
    uint8_t len16[2];
    SysWr16(len16, 8);
    uint8_t rep[16]{};
    r = oh0.IOCtlV(7, 2, 2, 1, {&ep, len16, rep}, {1, 2, 16});
    CHECK(r == 8 && rep[0] == 0x02 && rep[2] == 0x04 && rep[3] == 0x05);
    std::printf("ok: USB OH0\n");
}

void TestUsbHidVen() {
    DeviceUsbHid hid;
    hid.pollKeyboard = []() -> std::array<uint8_t, 8> { return {0x02, 0, 0x04, 0x05, 0, 0, 0, 0}; };
    DeviceUsbVen ven;

    uint8_t out[0x20]{};
    CHECK(hid.IOCtl(0, 0, nullptr, 0, out, sizeof(out)) == 0 && Rd32(out) == 0x50001u);
    CHECK(hid.IOCtl(0, 0, nullptr, 0, out, 4) == -4);

    uint8_t buf[0x180]{};
    CHECK(hid.IOCtl(0, 1, nullptr, 0, buf, sizeof(buf)) == 1); // GETDEVICECHANGE: 1 device
    CHECK(buf[1] == 0 && SysRd16(buf + 2) == 0x21 && SysRd16(buf + 4) == VirtualUsbKeyboard::VID &&
          SysRd16(buf + 6) == VirtualUsbKeyboard::PID && buf[10] == 0 && buf[11] == 1);
    uint8_t vbuf[0x180]{};
    CHECK(ven.IOCtl(0, 1, nullptr, 0, vbuf, sizeof(vbuf)) == 0); // VEN: nessun device vendor

    // GETDEVPARAMS (HID): descrittori BE agli offset documentati
    uint8_t pin[0x20]{};
    pin[1] = 0;
    SysWr16(pin + 2, 0x21);
    uint8_t pout[0x60]{};
    CHECK(hid.IOCtl(0, 3, pin, sizeof(pin), pout, sizeof(pout)) == 0);
    CHECK(SysRd16(pout + 36 + 8) == VirtualUsbKeyboard::VID);
    CHECK(pout[56] == 9 && pout[57] == 2);
    CHECK(pout[68 + 5] == 3);  // interface class HID
    CHECK(pout[80] == 7 && pout[80 + 2] == 0x81); // endpoint IN
    CHECK(pout[88] == 7 && pout[88 + 2] == 0x01); // endpoint OUT
    pin[8] = 1;
    CHECK(hid.IOCtl(0, 3, pin, sizeof(pin), pout, sizeof(pout)) == -4); // alt inesistente
    pin[8] = 0;
    uint8_t vout[0xC0]{};
    CHECK(ven.IOCtl(0, 3, pin, sizeof(pin), vout, sizeof(vout)) == -4); // VEN: device sconosciuto

    // CTRLMSG GET_DESCRIPTOR report (0x22) via HIDv5
    uint8_t par[0x20]{};
    SysWr16(par + 2, 0x21);
    par[8] = 0x80; par[9] = 6;
    SysWr16(par + 10, 0x2200);
    uint8_t rdesc[64]{};
    int32_t r = hid.IOCtlV(0, 18, 1, 1, {par, rdesc}, {0x20, 64});
    CHECK(r == 63 && rdesc[0] == 0x05 && rdesc[1] == 0x01);

    // INTRMSG IN via HIDv5 (par+8 == 0)
    std::memset(par + 8, 0, 4);
    uint8_t irep[8]{};
    r = hid.IOCtlV(0, 19, 1, 1, {par, irep}, {0x20, 8});
    CHECK(r == 8 && irep[0] == 0x02 && irep[2] == 0x04);
    std::printf("ok: USB HID/VEN\n");
}

void TestNcd() {
    const std::string path = "test_ncd_config.dat";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    DeviceNetNcd ncd;
    ncd.configPath = path;
    ncd.LoadConfig();
    CHECK(ncd.config.connType == 2 && ncd.config.connection[0].flags == 167);

    uint8_t cfg[DeviceNetNcd::CONFIG_SIZE]{};
    uint8_t res[8]{};
    CHECK(ncd.IOCtlV(3, 3, 0, 2, {cfg, res}, {(uint32_t)sizeof(cfg), (uint32_t)sizeof(res)}) == 0); // GETCONFIG
    CHECK(Rd32(res) == 0u && cfg[4] == 2 && cfg[8] == 167);

    uint8_t cfg2[DeviceNetNcd::CONFIG_SIZE];
    std::memcpy(cfg2, cfg, sizeof(cfg2));
    cfg2[12] = 192; cfg2[13] = 168; cfg2[14] = 1; cfg2[15] = 50;
    uint8_t res2[4]{};
    CHECK(ncd.IOCtlV(3, 4, 1, 1, {cfg2, res2}, {(uint32_t)sizeof(cfg2), 4}) == 0); // SETCONFIG
    CHECK(ncd.IOCtlV(3, 6, 1, 1, {cfg2, res2}, {(uint32_t)sizeof(cfg2), 4}) == 0); // WRITECONFIG

    DeviceNetNcd ncd2;
    ncd2.configPath = path;
    ncd2.LoadConfig();
    CHECK(ncd2.config.connection[0].ip[0] == 192 && ncd2.config.connection[0].ip[3] == 50);

    uint8_t ls[8]{};
    CHECK(ncd.IOCtlV(3, 7, 0, 1, {ls}, {8}) == 0 && Rd32(ls) == 0u && Rd32(ls + 4) == 3u); // LINK_WIRED

    uint8_t mres[4]{}, macb[8]{};
    CHECK(ncd.IOCtlV(3, 8, 0, 2, {mres, macb}, {4, 8}) == 0 && macb[0] == 0x02 && macb[5] == 0x01);

    uint8_t lockout[8]{};
    CHECK(ncd.IOCtlV(42, 1, 0, 1, {lockout}, {8}) == 0 && Rd32(lockout + 4) == 42u); // LOCK scrive fd
    uint8_t unlockIn[4]{};
    Wr32(unlockIn, 42);
    uint8_t uout[4]{};
    CHECK(ncd.IOCtlV(42, 2, 1, 1, {unlockIn, uout}, {4, 4}) == 0 && Rd32(uout) == 0u); // UNLOCK
    std::filesystem::remove(path, ec);
    std::printf("ok: NCD\n");
}

void TestMii() {
    auto def = MakeDefaultMii();
    CHECK(!IsEmptyMiiSlot(def.data()));
    CHECK(def[0x16] == 64 && def[0x17] == 64);
    // Nome Mii "MakeWiiGA" (limite campo 10 caratteri): primi char UTF-16BE "Make".
    CHECK(def[0x02] == 0 && def[0x03] == 'M');
    CHECK(def[0x04] == 0 && def[0x05] == 'a');
    CHECK(def[0x06] == 0 && def[0x07] == 'k');
    CHECK(def[0x08] == 0 && def[0x09] == 'e');

    auto db = BuildRflDb({def});
    CHECK(db.size() == RFL_DB_SIZE);
    CHECK(std::memcmp(db.data(), "RNOD", 4) == 0);
    CHECK(std::memcmp(db.data() + 6, def.data(), MII_RECORD_SIZE) == 0);
    CHECK(std::memcmp(db.data() + 0x1D00, "RNHD", 4) == 0);
    uint16_t crcStored = (uint16_t)(((uint16_t)db[RFL_DB_CRC_OFFSET] << 8) | db[RFL_DB_CRC_OFFSET + 1]);
    CHECK(MiiCrc16(db.data(), RFL_DB_CRC_OFFSET) == crcStored);

    auto blocks = BuildWiimoteMiiBlocks(def);
    CHECK(std::memcmp(blocks.data(), "RNCD", 4) == 0);
    CHECK(std::memcmp(blocks.data() + 6, def.data(), MII_RECORD_SIZE) == 0);
    CHECK(((blocks[750] << 8) | blocks[751]) == MiiCrc16(blocks.data(), 750));
    CHECK(std::memcmp(blocks.data(), blocks.data() + 752, 752) == 0);

    // Seeding NAND via DeviceFileSystem in una radice temporanea
    DeviceFileSystem fs;
    fs.nandRoot = "test_nand_mii";
    std::error_code ec;
    std::filesystem::remove_all("test_nand_mii", ec);
    CHECK(fs.SeedMiiDatabase());
    std::string hp = fs.MapNandPath("/shared2/menu/FaceLib/RFL_DB.dat");
    CHECK(std::filesystem::file_size(hp, ec) == RFL_DB_SIZE && !ec);
    std::vector<uint8_t> before;
    {
        FILE* f = std::fopen(hp.c_str(), "rb");
        CHECK(f != nullptr);
        before.resize(RFL_DB_SIZE);
        CHECK(std::fread(before.data(), 1, before.size(), f) == RFL_DB_SIZE);
        std::fclose(f);
    }
    CHECK(before == db);
    CHECK(fs.SeedMiiDatabase()); // seconda volta: nessuna sovrascrittura
    {
        FILE* f = std::fopen(hp.c_str(), "rb");
        std::vector<uint8_t> after(RFL_DB_SIZE);
        CHECK(f && std::fread(after.data(), 1, after.size(), f) == RFL_DB_SIZE);
        std::fclose(f);
        CHECK(after == before);
    }
    CHECK(fs.Open("/shared2/menu/FaceLib/RFL_DB.dat", 0) == 2);
    fs.BindHandle(77, "/shared2/menu/FaceLib/RFL_DB.dat");
    uint8_t hdr[4]{};
    CHECK(fs.Read(77, hdr, 4) == 4 && std::memcmp(hdr, "RNOD", 4) == 0);
    std::filesystem::remove_all("test_nand_mii", ec);

    // Lettura Mii dalla memoria Wiimote (HID read non-registro a 0x0FCA)
    DeviceUsbBt bt;
    bt.aclConnected = true;
    bt.intrDcid = 0x0041;
    bt.intrOpen = true;
    WiiBtPadInput pad{};
    auto rd = MakeAclHidOut(0x0041, 0xA2, 0x17, {0x00, 0x00, 0x0F, 0xCA, 0x00, 0x04});
    bt.aclInQueue.clear();
    bt.HandleAclOut(rd.data(), (uint32_t)rd.size(), pad);
    CHECK(!bt.aclInQueue.empty());
    const auto& pkt = bt.aclInQueue.back();
    CHECK(pkt.size() >= 19u && pkt[15] == 'R' && pkt[16] == 'N' && pkt[17] == 'C' && pkt[18] == 'D');
    std::printf("ok: Mii DB + memoria Wiimote\n");
}

void TestViLetterbox() {
    float x, y, w, h;
    CHECK(ComputeLetterbox(1920, 1080, 16.0f / 9.0f, x, y, w, h) &&
          std::fabs(w - 1920) < 0.01f && std::fabs(h - 1080) < 0.01f && std::fabs(x) < 0.01f && std::fabs(y) < 0.01f);
    CHECK(ComputeLetterbox(1920, 1080, 4.0f / 3.0f, x, y, w, h) &&
          std::fabs(w - 1440) < 0.01f && std::fabs(x - 240) < 0.01f && std::fabs(h - 1080) < 0.01f);
    CHECK(ComputeLetterbox(800, 600, 4.0f / 3.0f, x, y, w, h) && std::fabs(w - 800) < 0.01f && std::fabs(h - 600) < 0.01f);
    CHECK(ComputeLetterbox(720, 1280, 4.0f / 3.0f, x, y, w, h) && w == 720 &&
          std::fabs(h - 540.0f) < 0.01f && std::fabs(y - 370.0f) < 0.01f);

    auto& rt = g_Memory;
    rt.HandleMMIO_Write(0xCC002002, 0x0100, 2); // PAL, NIN=0 -> interlacciato
    CHECK(rt.ViInterlaced());
    rt.HandleMMIO_Write(0xCC002002, 0x0104, 2); // NIN=1 -> progressivo
    CHECK(!rt.ViInterlaced());
    std::printf("ok: VI letterbox/interlace\n");
}

void TestViFieldAddressing() {
    auto& rt = g_Memory;
    rt.disc.isOpen = true;
    // TFBL/BFBL separati via scritture 32-bit (FBB diretto, POFF=0)
    rt.HandleMMIO_Write(0xCC00201C, 0x00040000u, 4);
    rt.HandleMMIO_Write(0xCC002024, 0x00050000u, 4);
    CHECK(rt.viTopFb == 0x40000u && rt.viBottomFb == 0x50000u && rt.FieldSeparated());

    // Interlacciato (PAL, NIN=0): i campi avanzano a meta' frame
    rt.HandleMMIO_Write(0xCC002002, 0x0100, 2);
    CHECK(rt.ViInterlaced());
    PPCContext ctx{};
    ctx.msr = 0x8000u;
    ctx.pc = 0x80004000u;
    const uint64_t seq0 = rt.viFieldSeq.load();
    rt.lastViTbTicks = GetTimeBaseTicks() - 3000000;
    rt.CheckPendingInterrupts(&ctx);
    CHECK(rt.viFieldSeq.load() == seq0 + 1 && rt.viCurrentFieldTop && rt.CurrentFieldAddress() == 0x40000u);
    CHECK(rt.GetFieldHost() == rt.GuestToHost(0x40000u, rt.XfbBytes()));
    rt.lastViTbTicks = GetTimeBaseTicks() - 3000000;
    rt.CheckPendingInterrupts(&ctx);
    CHECK(rt.viFieldSeq.load() == seq0 + 2 && !rt.viCurrentFieldTop && rt.CurrentFieldAddress() == 0x50000u);

    // Mapping righe campo
    CHECK(ViFieldRows(576) == 288 && ViFieldRows(480) == 240);
    CHECK(ViFieldSourceLine(0, true) == 0 && ViFieldSourceLine(0, false) == 1);
    CHECK(ViFieldSourceLine(3, true) == 6 && ViFieldSourceLine(3, false) == 7);

    // TFBL == BFBL: non separati (weave da singolo buffer)
    rt.HandleMMIO_Write(0xCC002024, 0x00040000u, 4);
    CHECK(!rt.FieldSeparated());
    std::printf("ok: VI field addressing\n");
}

// Presentazione dell'XFB: la conversione YUYV->RGBA non deve mai spegnere righe. Prima
// del fix il presenter riempiva di nero le righe del campo non corrente, dimezzando la
// risoluzione verticale (testo con righe mancanti e sfarfallio a 30 Hz).
void TestXfbPresentation() {
    static_assert(!XfbRefreshDue(115, 100));
    static_assert(XfbRefreshDue(116, 100));
    static_assert(XfbRefreshDue(200, 100));
    static_assert(XfbRefreshDue(4, UINT64_MAX - 11));
    auto sampleR = [](uint32_t px) -> uint32_t { return px & 0xFFu; };
    auto alphaOf = [](uint32_t px) -> uint32_t { return (px >> 24) & 0xFFu; };

    // Crominanza non neutra: RGBA ha il rosso nel byte basso, come il presenter.
    {
        const uint8_t xfb[] = {81, 90, 81, 240, 41, 240, 41, 110};
        uint32_t dst[4]{};
        CHECK(ConvertXfbToRgba(xfb, 4, 1, dst, 4, false, true,
                               XfbDeinterlace::Weave, true) == 1);
        CHECK(dst[0] == 0xFF0000FFu && dst[1] == 0xFF0000FFu);
        CHECK(dst[2] == 0xFFFF0000u && dst[3] == 0xFFFF0000u);
    }

    // 1. Coppia YUYV bianca di libogc (0xC0,0x80): limited range -> grigio 205, come Dolphin.
    {
        std::vector<uint8_t> xfb = { 0xC0, 0x80, 0xC0, 0x80, 0x10, 0x80, 0x10, 0x80 };
        std::vector<uint32_t> dst(4, 0);
        const uint32_t rows = ConvertXfbToRgba(xfb.data(), 4, 1, dst.data(), 4, false, true,
                                              XfbDeinterlace::Weave, true);
        CHECK(rows == 1);
        CHECK(sampleR(dst[0]) == 205 && sampleR(dst[1]) == 205 && alphaOf(dst[0]) == 255);
        CHECK(sampleR(dst[2]) == 0 && alphaOf(dst[2]) == 255);
    }

    // 2. Memoria non inizializzata: nero opaco (non trasparente).
    {
        std::vector<uint8_t> xfb(4, 0);
        uint32_t dst[2] = { 0x11223344u, 0x11223344u };
        ConvertXfbToRgba(xfb.data(), 2, 1, dst, 2, false, true, XfbDeinterlace::Weave, true);
        CHECK(dst[0] == 0xFF000000u && dst[1] == 0xFF000000u);
    }

    // 3. Weave (default): ogni riga di uscita viene dalla riga omonima, nessuna riga nera.
    {
        const uint32_t W = 4, H = 8;
        std::vector<uint8_t> xfb((size_t)W * H * 2, 0);
        for (uint32_t y = 0; y < H; ++y) {
            uint8_t* row = &xfb[(size_t)y * W * 2];
            const uint8_t lum = (uint8_t)(40 + y * 20);
            for (uint32_t i = 0; i < W * 2; i += 2) { row[i] = lum; row[i + 1] = 0x80; }
        }
        std::vector<uint32_t> dst((size_t)W * H, 0);
        const uint32_t rows = ConvertXfbToRgba(xfb.data(), W, H, dst.data(), W, false, true,
                                              XfbDeinterlace::Weave, true);
        CHECK(rows == H);
        for (uint32_t y = 0; y < H; ++y) {
            CHECK(sampleR(dst[y * W]) != 0);          // nessuna riga spenta
            CHECK(sampleR(dst[y * W]) == sampleR(dst[y * W + 1]));
            if (y + 1 < H) CHECK(sampleR(dst[(y + 1) * W]) > sampleR(dst[y * W]));
        }
    }

    // 4. Bob (opzionale): righe del campo corrente raddoppiate, senza righe nere.
    {
        const uint32_t W = 4, H = 8;
        std::vector<uint8_t> xfb((size_t)W * H * 2, 0);
        for (uint32_t y = 0; y < H; ++y) {
            uint8_t* row = &xfb[(size_t)y * W * 2];
            const uint8_t lum = (uint8_t)(40 + y * 20);
            for (uint32_t i = 0; i < W * 2; i += 2) { row[i] = lum; row[i + 1] = 0x80; }
        }
        auto expR = [](uint32_t srcRow) -> uint32_t {
            const int c0 = 40 + (int)srcRow * 20 - 16;
            int v = (298 * c0 + 128) >> 8;
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            return (uint32_t)v;
        };
        std::vector<uint32_t> top((size_t)W * H, 0), bot((size_t)W * H, 0);
        ConvertXfbToRgba(xfb.data(), W, H, top.data(), W, false, true, XfbDeinterlace::Bob, true);
        ConvertXfbToRgba(xfb.data(), W, H, bot.data(), W, false, true, XfbDeinterlace::Bob, false);
        for (uint32_t y = 0; y < H; y += 2) {
            CHECK(top[y * W] == top[(y + 1) * W]);
            CHECK(bot[y * W] == bot[(y + 1) * W]);
            CHECK(sampleR(top[y * W]) == expR(y));      // campo top: righe pari
            CHECK(sampleR(bot[y * W]) == expR(y + 1));  // campo bottom: righe dispari
        }
    }

    // 5. fieldMode (buffer di campo separati): solo le righe del campo corrente, dal suo buffer.
    {
        const uint32_t W = 4, H = 8;
        std::vector<uint8_t> xfb((size_t)W * H * 2, 0);
        for (uint32_t y = 0; y < H; ++y) {
            uint8_t* row = &xfb[(size_t)y * W * 2];
            const uint8_t lum = (uint8_t)(40 + y * 20);
            for (uint32_t i = 0; i < W * 2; i += 2) { row[i] = lum; row[i + 1] = 0x80; }
        }
        std::vector<uint32_t> top((size_t)W * H, 0), bot((size_t)W * H, 0);
        CHECK(ConvertXfbToRgba(xfb.data(), W, H, top.data(), W, true, true,
                               XfbDeinterlace::Weave, true) == ViFieldRows(H));
        ConvertXfbToRgba(xfb.data(), W, H, bot.data(), W, true, false, XfbDeinterlace::Weave, true);
        CHECK(sampleR(bot[0]) > sampleR(top[0])); // il campo bottom parte dalla riga 1
    }

    // 6. Larghezza dispari: l'ultimo pixel non resta nero.
    {
        std::vector<uint8_t> xfb = { 0xC0, 0x80, 0xC0, 0x80, 0xC0, 0x80 };
        uint32_t dst[3] = { 0, 0, 0 };
        ConvertXfbToRgba(xfb.data(), 3, 1, dst, 3, false, true, XfbDeinterlace::Weave, true);
        CHECK(sampleR(dst[2]) != 0 && alphaOf(dst[2]) == 255);
    }

    // 7. Parsing della modalita' di presentazione.
    bool ok = false;
    CHECK(ParseXfbDeinterlace("weave", &ok) == XfbDeinterlace::Weave && ok);
    CHECK(ParseXfbDeinterlace("0", &ok) == XfbDeinterlace::Weave && ok);
    CHECK(ParseXfbDeinterlace("BOB", &ok) == XfbDeinterlace::Bob && ok);
    CHECK(ParseXfbDeinterlace("boh", &ok) == XfbDeinterlace::Weave && !ok);
    std::printf("ok: XFB presentation (weave/bob, nessuna riga spenta)\n");
}

void TestFsNicheIoctls() {
    DeviceFileSystem fs;
    fs.nandRoot = "test_nand_fs";
    std::error_code ec;
    std::filesystem::remove_all("test_nand_fs", ec);

    auto MakeAttrBlock = [](uint8_t* b, const char* path, uint32_t uid, uint16_t gid,
                            uint8_t own, uint8_t grp, uint8_t oth, uint8_t attr) {
        std::memset(b, 0, 76);
        Wr32(b, uid);
        b[4] = (uint8_t)(gid >> 8);
        b[5] = (uint8_t)gid;
        std::strncpy(reinterpret_cast<char*>(b + 6), path, 63);
        b[70] = own; b[71] = grp; b[72] = oth; b[73] = attr;
    };

    uint8_t blk[76];
    MakeAttrBlock(blk, "/dir1", 0x1000, 0x20, 3, 1, 0, 0x80);
    CHECK(fs.IOCtl(2, 3, blk, sizeof(blk), nullptr, 0) == 0); // CREATEDIR
    CHECK(std::filesystem::is_directory("test_nand_fs/dir1", ec));

    uint8_t path64[64]{};
    std::strcpy(reinterpret_cast<char*>(path64), "/dir1");
    uint8_t out[76];
    CHECK(fs.IOCtl(2, 6, path64, 64, out, sizeof(out)) == 0); // GETATTR dagli attributi salvati
    CHECK(Rd32(out) == 0x1000u && (((uint32_t)out[4] << 8) | out[5]) == 0x20u);
    CHECK(out[70] == 3 && out[71] == 1 && out[72] == 0 && out[73] == 0x80);

    MakeAttrBlock(blk, "/dir1", 0x1000, 0x20, 2, 2, 2, 0x00);
    CHECK(fs.IOCtl(2, 5, blk, sizeof(blk), nullptr, 0) == 0); // SETATTR persiste
    CHECK(fs.IOCtl(2, 6, path64, 64, out, sizeof(out)) == 0);
    CHECK(out[70] == 2 && out[71] == 2 && out[72] == 2 && out[73] == 0x00);

    // SETFILEVERCTRL / SHUTDOWN / ioctl sconosciuto
    CHECK(fs.IOCtl(2, 10, blk, sizeof(blk), nullptr, 0) == 0);
    CHECK(fs.IOCtl(2, 13, nullptr, 0, nullptr, 0) == 0);
    CHECK(fs.IOCtl(2, 0x77, nullptr, 0, nullptr, 0) == -101);
    CHECK(fs.IOCtlV(2, 0x77, 0, 0, {}, {}) == -101);

    // CREATEFILE + GETFILESTATS
    MakeAttrBlock(blk, "/dir1/file.bin", 0, 0, 3, 3, 3, 0);
    CHECK(fs.IOCtl(2, 9, blk, sizeof(blk), nullptr, 0) == 0);
    fs.BindHandle(9, "/dir1/file.bin");
    const uint8_t data[5] = {1, 2, 3, 4, 5};
    CHECK(fs.Write(9, data, 5) == 5);
    uint8_t stats[8];
    CHECK(fs.IOCtl(9, 11, nullptr, 0, stats, sizeof(stats)) == 0);
    CHECK(Rd32(stats) == 5u && Rd32(stats + 4) == 5u); // size, posizione seek
    for (const char* nm : {"test_nand_fs/dir1/a.txt", "test_nand_fs/dir1/bb.bin"}) {
        FILE* f = std::fopen(nm, "wb");
        CHECK(f != nullptr);
        std::fputc('x', f);
        std::fclose(f);
    }

    // READDIR layout (2 in, 2 out): voci packed ordinate, conteggio in out[1]
    uint8_t dirp[64]{};
    std::strcpy(reinterpret_cast<char*>(dirp), "/dir1");
    uint8_t maxb[4];
    Wr32(maxb, 8);
    uint8_t list[13 * 8]{};
    uint8_t cntb[4]{};
    {
        std::vector<uint8_t*> ptrs{dirp, maxb, list, cntb};
        std::vector<uint32_t> lens{64, 4, 13 * 8, 4};
        CHECK(fs.IOCtlV(2, 4, 2, 2, ptrs, lens) == 0);
    }
    CHECK(Rd32(cntb) == 3u);
    CHECK(std::memcmp(list, "a.txt\0bb.bin\0file.bin\0", 22) == 0);

    // READDIR layout count-only (1 in, 1 out)
    uint8_t cntOnly[4];
    Wr32(cntOnly, 8);
    {
        std::vector<uint8_t*> ptrs{dirp, cntOnly};
        std::vector<uint32_t> lens{64, 4};
        CHECK(fs.IOCtlV(2, 4, 1, 1, ptrs, lens) == 0);
    }
    CHECK(Rd32(cntOnly) == 3u);

    // GETUSAGE
    uint8_t blocks[4]{}, inodes[4]{};
    {
        std::vector<uint8_t*> ptrs{dirp, blocks, inodes};
        std::vector<uint32_t> lens{64, 4, 4};
        CHECK(fs.IOCtlV(2, 12, 1, 2, ptrs, lens) == 0);
    }
    CHECK(Rd32(blocks) >= 1u && Rd32(inodes) >= 1u);
    std::filesystem::remove_all("test_nand_fs", ec);
    std::printf("ok: FS niche ioctls\n");
}

void TestEsViewsIoctls() {
    DiscImageReader disc;
    disc.isOpen = true;
    disc.isWiiDisc = true;
    disc.gameId = "RSPE01";
    DeviceES es;
    es.disc = &disc;
    es.nandRoot = "test_nand_es";
    std::error_code ec;
    std::filesystem::remove_all("test_nand_es", ec);

    auto Put64 = [](uint8_t* p, uint64_t v) {
        Wr32(p, (uint32_t)(v >> 32));
        Wr32(p + 4, (uint32_t)v);
    };
    auto Get64 = [](const uint8_t* p) -> uint64_t {
        return ((uint64_t)Rd32(p) << 32) | (uint64_t)Rd32(p + 4);
    };

    const uint64_t tid = 0x0001000052535045ULL; // 0x00010000 + "RSPE"

    // Ticket sintetico (0x2A4) con gli offset reali del formato
    std::vector<uint8_t> tik(0x2A4, 0);
    Put64(tik.data() + 0x1D0, 0x1122334455667788ULL); // ticket_id
    Wr32(tik.data() + 0x1D8, 0x04030201);             // device_id
    Put64(tik.data() + 0x1DC, tid);                   // title_id
    tik[0x1E4] = 0xFF; tik[0x1E5] = 0xFF;             // access_mask
    Wr32(tik.data() + 0x1E8, 0x00010002);             // permitted_title_id
    Wr32(tik.data() + 0x1EC, 0xFFFFFFFF);             // permitted_title_mask
    es.discTicket = tik;

    // TMD sintetico: header 0x1E4 + 2 record contenuto da 36 byte
    std::vector<uint8_t> tmd(0x1E4 + 36 * 2, 0);
    Put64(tmd.data() + 0x184, 0x0000000100000038ULL); // ios_id
    Put64(tmd.data() + 0x18C, tid);                   // title_id
    tmd[0x1DD] = 1;                                   // title_version = 1
    tmd[0x1DF] = 2;                                   // num_contents = 2
    Wr32(tmd.data() + 0x1E4, 1);                      // content[0].id
    tmd[0x1EB] = 1;                                   // content[0].type
    Wr32(tmd.data() + 0x1E4 + 36, 2);                 // content[1].id
    tmd[0x1E4 + 36 + 7] = 1;                          // content[1].type
    es.discTmd = tmd;

    uint8_t tin[8];
    Put64(tin, tid);

    // GETDEVICEID (IOCtlV 0x07 e forma IOCtl)
    uint8_t dev[4]{};
    { std::vector<uint8_t*> p{dev}; std::vector<uint32_t> l{4};
      CHECK(es.IOCtlV(5, 0x07, 0, 1, p, l) == 0 && Rd32(dev) == 0x04030201u); }
    CHECK(es.IOCtl(5, 0x07, nullptr, 0, dev, 4) == 0 && Rd32(dev) == 0x04030201u);

    // GETTITLEID 0x20
    uint8_t tb[8]{};
    { std::vector<uint8_t*> p{tb}; std::vector<uint32_t> l{8};
      CHECK(es.IOCtlV(5, 0x20, 0, 1, p, l) == 0 && Get64(tb) == tid); }

    // GETVIEWCNT 0x12: 1 per il titolo del disco, 0 per un titolo ignoto
    uint8_t vc[4]{};
    { std::vector<uint8_t*> p{tin, vc}; std::vector<uint32_t> l{8, 4};
      CHECK(es.IOCtlV(5, 0x12, 1, 1, p, l) == 0 && Rd32(vc) == 1u); }
    uint8_t uin[8];
    Put64(uin, 0x0001000099999999ULL);
    uint8_t vc2[4];
    std::memset(vc2, 0xFF, sizeof(vc2));
    { std::vector<uint8_t*> p{uin, vc2}; std::vector<uint32_t> l{8, 4};
      CHECK(es.IOCtlV(5, 0x12, 1, 1, p, l) == 0 && Rd32(vc2) == 0u); }

    // GETVIEWS 0x13: vista costruita dal ticket del disco
    uint8_t maxv[4];
    Wr32(maxv, 1);
    uint8_t view[0xD8]{};
    { std::vector<uint8_t*> p{tin, maxv, view}; std::vector<uint32_t> l{8, 4, 0xD8};
      CHECK(es.IOCtlV(5, 0x13, 2, 1, p, l) == 0); }
    CHECK(Get64(view + 4) == 0x1122334455667788ULL); // ticket_id
    CHECK(Rd32(view + 12) == 0x04030201u);           // device_id
    CHECK(Get64(view + 16) == tid);                  // title_id
    CHECK(view[24] == 0xFF && view[37] == 0);        // access_mask, common_key_index

    // GETTMDVIEWCNT 0x14 / GETTMDVIEWS 0x15
    uint8_t vs[4]{};
    { std::vector<uint8_t*> p{tin, vs}; std::vector<uint32_t> l{8, 4};
      CHECK(es.IOCtlV(5, 0x14, 1, 1, p, l) == 0 && Rd32(vs) == 0x7Cu); }
    uint8_t tsz[4];
    Wr32(tsz, 0x7C);
    uint8_t tview[0x7C]{};
    { std::vector<uint8_t*> p{tin, tsz, tview}; std::vector<uint32_t> l{8, 4, 0x7C};
      CHECK(es.IOCtlV(5, 0x15, 2, 1, p, l) == 0); }
    CHECK(Get64(tview + 0x0C) == tid);                    // title_id @tmd 0x18C - 0x180
    CHECK(((tview[0x58] << 8) | tview[0x59]) == 1);       // title_version
    CHECK(((tview[0x5A] << 8) | tview[0x5B]) == 2);       // num_contents
    CHECK(Rd32(tview + 0x5C) == 1u && Rd32(tview + 0x5C + 16) == 2u); // content ids

    // DIGETTMDSIZE 0x39 / DIGETTMD 0x3A (blob grezzi dal disco)
    uint8_t rawsz[4]{};
    { std::vector<uint8_t*> p{rawsz}; std::vector<uint32_t> l{4};
      CHECK(es.IOCtlV(5, 0x39, 0, 1, p, l) == 0 && Rd32(rawsz) == (uint32_t)tmd.size()); }
    uint8_t rawbuf[0x1E4 + 36 * 2]{};
    uint8_t rszin[4];
    Wr32(rszin, (uint32_t)sizeof(rawbuf));
    { std::vector<uint8_t*> p{rszin, rawbuf}; std::vector<uint32_t> l{4, (uint32_t)sizeof(rawbuf)};
      CHECK(es.IOCtlV(5, 0x3A, 1, 1, p, l) == 0); }
    CHECK(std::memcmp(rawbuf, tmd.data(), tmd.size()) == 0);

    // DIGETTMDVIEWSIZE 0x19 / DIGETTICKETVIEW 0x1B con input vuoto (contesto disco)
    uint8_t dummy = 0;
    uint8_t dvs[4]{};
    { std::vector<uint8_t*> p{&dummy, dvs}; std::vector<uint32_t> l{0, 4};
      CHECK(es.IOCtlV(5, 0x19, 1, 1, p, l) == 0 && Rd32(dvs) == 0x7Cu); }
    uint8_t dview[0xD8]{};
    { std::vector<uint8_t*> p{&dummy, dview}; std::vector<uint32_t> l{0, 0xD8};
      CHECK(es.IOCtlV(5, 0x1B, 1, 1, p, l) == 0); }
    CHECK(std::memcmp(dview, view, 0xD8) == 0);

    // GETSTOREDTMDSIZE 0x34 / GETSTOREDTMD 0x35
    uint8_t ssz[4]{};
    { std::vector<uint8_t*> p{tin, ssz}; std::vector<uint32_t> l{8, 4};
      CHECK(es.IOCtlV(5, 0x34, 1, 1, p, l) == 0 && Rd32(ssz) == (uint32_t)tmd.size()); }
    uint8_t sbuf[0x1E4 + 36 * 2]{};
    { std::vector<uint8_t*> p{tin, maxv, sbuf}; std::vector<uint32_t> l{8, 4, (uint32_t)sizeof(sbuf)};
      CHECK(es.IOCtlV(5, 0x35, 2, 1, p, l) == 0); }
    CHECK(std::memcmp(sbuf, tmd.data(), tmd.size()) == 0);

    // GETTITLECONTENTSCNT 0x10 / GETTITLECONTENTS 0x11 (dal TMD del disco)
    uint8_t cc[4]{};
    { std::vector<uint8_t*> p{tin, cc}; std::vector<uint32_t> l{8, 4};
      CHECK(es.IOCtlV(5, 0x10, 1, 1, p, l) == 0 && Rd32(cc) == 2u); }
    uint8_t cmax[4];
    Wr32(cmax, 4);
    uint8_t cids[16]{};
    { std::vector<uint8_t*> p{tin, cmax, cids}; std::vector<uint32_t> l{8, 4, 16};
      CHECK(es.IOCtlV(5, 0x11, 2, 1, p, l) == 0); }
    CHECK(Rd32(cids) == 1u && Rd32(cids + 4) == 2u);

    // GETSTOREDCONTENTCNT 0x32 da TMD in input
    uint8_t cc2[4]{};
    { std::vector<uint8_t*> p{tmd.data(), cc2};
      std::vector<uint32_t> l{(uint32_t)tmd.size(), 4};
      CHECK(es.IOCtlV(5, 0x32, 1, 1, p, l) == 0 && Rd32(cc2) == 2u); }

    // GETBOOT2VERSION 0x2E -> 4; GETCONSUMPTION 0x16 -> 0
    uint8_t b2[4]{};
    { std::vector<uint8_t*> p{b2}; std::vector<uint32_t> l{4};
      CHECK(es.IOCtlV(5, 0x2E, 0, 1, p, l) == 0 && Rd32(b2) == 4u); }
    uint8_t cons[4];
    std::memset(cons, 0xFF, sizeof(cons));
    { std::vector<uint8_t*> p{tin, cons}; std::vector<uint32_t> l{8, 4};
      CHECK(es.IOCtlV(5, 0x16, 1, 1, p, l) == 0 && Rd32(cons) == 0u); }

    // GET_TICKET_SIZE_FROM_VIEW 0x43 sulla vista ottenuta
    uint8_t tsz2[4]{};
    { std::vector<uint8_t*> p{view, tsz2}; std::vector<uint32_t> l{0xD8, 4};
      CHECK(es.IOCtlV(5, 0x43, 1, 1, p, l) == 0 && Rd32(tsz2) == 0x2A4u); }

    // GETTITLECNT/GETOWNEDTITLECNT/GETTITLES su NAND sintetica
    std::filesystem::create_directories("test_nand_es/title/00010000/41414141/content", ec);
    std::filesystem::create_directories("test_nand_es/title/00010001/42424242", ec);
    uint8_t tc[4]{};
    { std::vector<uint8_t*> p{tc}; std::vector<uint32_t> l{4};
      CHECK(es.IOCtlV(5, 0x0E, 0, 1, p, l) == 0 && Rd32(tc) == 2u); }
    uint8_t oc[4]{};
    { std::vector<uint8_t*> p{oc}; std::vector<uint32_t> l{4};
      CHECK(es.IOCtlV(5, 0x0C, 0, 1, p, l) == 0 && Rd32(oc) == 1u); }
    uint8_t tmax[4];
    Wr32(tmax, 4);
    uint8_t tlist[32]{};
    { std::vector<uint8_t*> p{tmax, tlist}; std::vector<uint32_t> l{4, 32};
      CHECK(es.IOCtlV(5, 0x0F, 1, 1, p, l) == 0); }
    CHECK(Get64(tlist) == 0x0001000041414141ULL);
    CHECK(Get64(tlist + 8) == 0x0001000142424242ULL);

    // GETTITLEDIR 0x1D dall'id in input (dopo lo scan: crea la directory dati)
    uint8_t dirbuf[64]{};
    { std::vector<uint8_t*> p{tin, dirbuf}; std::vector<uint32_t> l{8, 64};
      CHECK(es.IOCtlV(5, 0x1D, 1, 1, p, l) == 0); }
    CHECK(std::memcmp(dirbuf, "/title/00010000/52535045/data", 29) == 0);

    std::filesystem::remove_all("test_nand_es", ec);
    std::printf("ok: ES views/niche ioctls\n");
}

void TestEsContentIoctls() {
    DiscImageReader disc;
    disc.isOpen = true;
    disc.isWiiDisc = true;
    disc.gameId = "AAAA01";
    DeviceES es;
    es.disc = &disc;
    es.nandRoot = "test_nand_es3";
    std::error_code ec;
    std::filesystem::remove_all("test_nand_es3", ec);

    auto Put64 = [](uint8_t* p, uint64_t v) {
        Wr32(p, (uint32_t)(v >> 32));
        Wr32(p + 4, (uint32_t)v);
    };
    auto MakeTmd = [&](uint64_t tid, const std::vector<std::pair<uint32_t, uint64_t>>& contents) {
        std::vector<uint8_t> tmd(0x1E4 + 36 * contents.size(), 0);
        Put64(tmd.data() + 0x18C, tid);
        uint32_t num = (uint32_t)contents.size();
        tmd[0x1DE] = (uint8_t)(num >> 8);
        tmd[0x1DF] = (uint8_t)num;
        for (size_t i = 0; i < contents.size(); ++i) {
            uint8_t* rec = tmd.data() + 0x1E4 + 36 * i;
            Wr32(rec, contents[i].first);
            rec[7] = 1; // type: normale (non optional, non shared)
            Put64(rec + 8, contents[i].second);
        }
        return tmd;
    };
    auto WriteBytes = [](const std::string& path, const uint8_t* data, size_t len) {
        std::filesystem::path p(path);
        std::error_code e2;
        std::filesystem::create_directories(p.parent_path(), e2);
        FILE* f = std::fopen(path.c_str(), "wb");
        CHECK(f != nullptr);
        if (len) CHECK(std::fwrite(data, 1, len, f) == len);
        std::fclose(f);
    };
    auto WriteText = [&](const std::string& path, const char* txt) {
        WriteBytes(path, reinterpret_cast<const uint8_t*>(txt), std::strlen(txt));
    };

    // Titolo AAAA in NAND con due contenuti .app
    const uint64_t tidA = 0x0001000041414141ULL;
    auto tmdA = MakeTmd(tidA, {{1, 5}, {2, 3}});
    es.discTmd = tmdA; // il TMD del titolo attivo (disco) per OpenContent deterministico
    WriteBytes("test_nand_es3/title/00010000/41414141/content/title.tmd", tmdA.data(), tmdA.size());
    WriteText("test_nand_es3/title/00010000/41414141/content/00000001.app", "HELLO");
    WriteText("test_nand_es3/title/00010000/41414141/content/00000002.app", "BYE");

    uint8_t tidAb[8];
    Put64(tidAb, tidA);
    uint8_t viewD[0xD8]{};
    uint8_t idx0[4]{};
    uint8_t idx1[4];
    Wr32(idx1, 1);
    uint8_t idx5[4];
    Wr32(idx5, 5);

    // OPENCONTENT (title_id, ticket view ignorata, indice) -> cfd come ritorno IPC
    int32_t cfd = es.IOCtlV(5, 0x24, 3, 0, {tidAb, viewD, idx0}, {8, 0xD8, 4});
    CHECK(cfd == 0);
    uint8_t cfdB[4];
    Wr32(cfdB, (uint32_t)cfd);
    uint8_t buf[8]{};
    CHECK(es.IOCtlV(5, 0x0A, 1, 1, {cfdB, buf}, {4, 5}) == 5 && std::memcmp(buf, "HELLO", 5) == 0);

    // SEEKCONTENT set/cur/end
    uint8_t off1[4];
    Wr32(off1, 1);
    uint8_t mode0[4]{};
    uint8_t mode2[4];
    Wr32(mode2, 2);
    uint8_t offM1[4];
    Wr32(offM1, 0xFFFFFFFFu);
    CHECK(es.IOCtlV(5, 0x23, 3, 0, {cfdB, off1, mode0}, {4, 4, 4}) == 1);
    uint8_t buf4[4]{};
    CHECK(es.IOCtlV(5, 0x0A, 1, 1, {cfdB, buf4}, {4, 4}) == 4 && std::memcmp(buf4, "ELLO", 4) == 0);
    CHECK(es.IOCtlV(5, 0x23, 3, 0, {cfdB, offM1, mode2}, {4, 4, 4}) == 4);
    uint8_t buf1[1]{};
    CHECK(es.IOCtlV(5, 0x0A, 1, 1, {cfdB, buf1}, {4, 1}) == 1 && buf1[0] == 'O');

    // CLOSECONTENT, poi lettura su handle chiuso -> ES_EINVAL
    CHECK(es.IOCtlV(5, 0x0B, 1, 0, {cfdB}, {4}) == 0);
    CHECK(es.IOCtlV(5, 0x0A, 1, 1, {cfdB, buf}, {4, 5}) == -1017);

    // Errori: indice fuori range, titolo senza TMD
    CHECK(es.IOCtlV(5, 0x24, 3, 0, {tidAb, viewD, idx5}, {8, 0xD8, 4}) == -1017);
    uint8_t tidU[8];
    Put64(tidU, 0x0001000099999999ULL);
    CHECK(es.IOCtlV(5, 0x24, 3, 0, {tidU, viewD, idx0}, {8, 0xD8, 4}) == -106);

    // OPEN_ACTIVE_TITLE_CONTENT sul titolo del disco, poi LAUNCH + GETTITLEID
    int32_t cfd2 = es.IOCtlV(5, 0x09, 1, 0, {idx1}, {4});
    CHECK(cfd2 == 0);
    uint8_t cfd2B[4];
    Wr32(cfd2B, (uint32_t)cfd2);
    uint8_t buf3[3]{};
    CHECK(es.IOCtlV(5, 0x0A, 1, 1, {cfd2B, buf3}, {4, 3}) == 3 && std::memcmp(buf3, "BYE", 3) == 0);
    CHECK(es.IOCtlV(5, 0x0B, 1, 0, {cfd2B}, {4}) == 0);
    CHECK(es.IOCtlV(5, 0x08, 2, 0, {tidAb, viewD}, {8, 0xD8}) == 0); // LAUNCH
    uint8_t tb[8]{};
    CHECK(es.IOCtlV(5, 0x20, 0, 1, {tb}, {8}) == 0);
    CHECK((((uint64_t)Rd32(tb) << 32) | Rd32(tb + 4)) == tidA);

    // ---- Importazione minima del titolo XXXX ----
    const uint64_t tidX = 0x0001000058585858ULL;
    auto tmdX = MakeTmd(tidX, {{7, 4}});
    std::vector<uint8_t> tikX(0x2A4, 0);
    Put64(tikX.data() + 0x1D0, 0xAABBCCDDEEFF0011ULL); // ticket_id
    Put64(tikX.data() + 0x1DC, tidX);                   // title_id
    uint8_t tidXb[8];
    Put64(tidXb, tidX);
    uint8_t certD[4]{};
    uint8_t viewX[0xD8]{};

    // ADDTICKET -> content/title.tik in NAND
    CHECK(es.IOCtlV(5, 0x01, 3, 0, {tikX.data(), certD, certD}, {(uint32_t)tikX.size(), 4, 4}) == 0);
    CHECK(std::filesystem::exists("test_nand_es3/title/00010000/58585858/content/title.tik", ec));
    // ADDTMD -> contesto
    CHECK(es.IOCtlV(5, 0x2B, 1, 0, {tmdX.data()}, {(uint32_t)tmdX.size()}) == 0);
    // ADDTITLESTART -> staging /import con title.tmd
    CHECK(es.IOCtlV(5, 0x02, 4, 0, {tmdX.data(), certD, viewX, certD}, {(uint32_t)tmdX.size(), 4, 0xD8, 4}) == 0);
    CHECK(std::filesystem::exists("test_nand_es3/import/00010000/58585858/content/title.tmd", ec));
    // ADDCONTENTSTART/DATA/FINISH (id=7, "ABCD")
    uint8_t cid7[4];
    Wr32(cid7, 7);
    CHECK(es.IOCtlV(5, 0x03, 2, 0, {tidXb, cid7}, {8, 4}) == 0);
    uint8_t fdD[4]{};
    uint8_t data4[4] = {'A', 'B', 'C', 'D'};
    CHECK(es.IOCtlV(5, 0x04, 2, 0, {fdD, data4}, {4, 4}) == 0);
    CHECK(es.IOCtlV(5, 0x05, 1, 0, {fdD}, {4}) == 0);
    {
        uint8_t rb[4]{};
        FILE* f = std::fopen("test_nand_es3/import/00010000/58585858/content/00000007.app", "rb");
        CHECK(f != nullptr);
        CHECK(std::fread(rb, 1, 4, f) == 4);
        std::fclose(f);
        CHECK(std::memcmp(rb, "ABCD", 4) == 0);
    }
    // ADDTITLEFINISH: staging fuso in /title (ticket preservato)
    CHECK(es.IOCtlV(5, 0x06, 0, 0, {}, {}) == 0);
    CHECK(std::filesystem::exists("test_nand_es3/title/00010000/58585858/content/00000007.app", ec));
    CHECK(std::filesystem::exists("test_nand_es3/title/00010000/58585858/content/title.tmd", ec));
    CHECK(std::filesystem::exists("test_nand_es3/title/00010000/58585858/content/title.tik", ec));
    CHECK(!std::filesystem::exists("test_nand_es3/import/00010000/58585858", ec));

    // Conteggio contenuti dal TMD installato (file .app in NAND)
    uint8_t cc[4]{};
    CHECK(es.IOCtlV(5, 0x10, 1, 1, {tidXb, cc}, {8, 4}) == 0 && Rd32(cc) == 1u);
    uint8_t vc[4]{};
    CHECK(es.IOCtlV(5, 0x12, 1, 1, {tidXb, vc}, {8, 4}) == 0 && Rd32(vc) == 1u);

    // DELETETICKET con la vista del ticket importato
    uint8_t viewB[0xD8]{};
    Put64(viewB + 4, 0xAABBCCDDEEFF0011ULL);
    Put64(viewB + 16, tidX);
    CHECK(es.IOCtlV(5, 0x18, 1, 0, {viewB}, {0xD8}) == 0);
    CHECK(!std::filesystem::exists("test_nand_es3/title/00010000/58585858/content/title.tik", ec));

    // DELETE_CONTENT (title_id, content_id)
    CHECK(es.IOCtlV(5, 0x3E, 2, 0, {tidXb, cid7}, {8, 4}) == 0);
    CHECK(!std::filesystem::exists("test_nand_es3/title/00010000/58585858/content/00000007.app", ec));

    // ---- ADDTITLECANCEL ----
    const uint64_t tidY = 0x0001000059595959ULL;
    auto tmdY = MakeTmd(tidY, {{9, 2}});
    std::vector<uint8_t> tikY(0x2A4, 0);
    Put64(tikY.data() + 0x1DC, tidY);
    uint8_t tidYb[8];
    Put64(tidYb, tidY);
    CHECK(es.IOCtlV(5, 0x01, 1, 0, {tikY.data()}, {(uint32_t)tikY.size()}) == 0);
    CHECK(es.IOCtlV(5, 0x02, 4, 0, {tmdY.data(), certD, viewX, certD}, {(uint32_t)tmdY.size(), 4, 0xD8, 4}) == 0);
    uint8_t cid9[4];
    Wr32(cid9, 9);
    CHECK(es.IOCtlV(5, 0x03, 2, 0, {tidYb, cid9}, {8, 4}) == 0);
    CHECK(es.IOCtlV(5, 0x2F, 0, 0, {}, {}) == -1017); // contenuto in corso: cancel rifiutato
    uint8_t data2[2] = {'Z', 'Z'};
    CHECK(es.IOCtlV(5, 0x04, 2, 0, {fdD, data2}, {4, 2}) == 0);
    CHECK(es.IOCtlV(5, 0x05, 1, 0, {fdD}, {4}) == 0);
    CHECK(es.IOCtlV(5, 0x2F, 0, 0, {}, {}) == 0);
    CHECK(!std::filesystem::exists("test_nand_es3/import/00010000/59595959", ec));

    // ---- DELETETITLECONTENT / DELETETITLE sul titolo AAAA ----
    CHECK(es.IOCtlV(5, 0x22, 1, 0, {tidAb}, {8}) == 0);
    CHECK(!std::filesystem::exists("test_nand_es3/title/00010000/41414141/content/00000001.app", ec));
    CHECK(std::filesystem::exists("test_nand_es3/title/00010000/41414141/content/title.tmd", ec));
    CHECK(es.IOCtlV(5, 0x17, 1, 0, {tidAb}, {8}) == 0);
    CHECK(!std::filesystem::exists("test_nand_es3/title/00010000/41414141", ec));
    uint8_t tc[4]{};
    CHECK(es.IOCtlV(5, 0x0E, 0, 1, {tc}, {4}) == 0 && Rd32(tc) == 2u); // restano XXXX e YYYY (ticket)

    std::filesystem::remove_all("test_nand_es3", ec);
    std::printf("ok: ES content streams + import\n");
}

static void TestBatSpr() {
    PPCContext ctx{};
    ctx.Reset();
    CHECK(PPC_GetSPR(&ctx, 528) == 0 && PPC_GetSPR(&ctx, 560) == 0);
    PPC_SetSPR(&ctx, 528, 0x11111111u); // IBAT0U
    PPC_SetSPR(&ctx, 543, 0x22222222u); // DBAT3L
    PPC_SetSPR(&ctx, 560, 0x33333333u); // IBAT4U
    PPC_SetSPR(&ctx, 575, 0x44444444u); // DBAT7L
    CHECK(PPC_GetSPR(&ctx, 528) == 0x11111111u);
    CHECK(PPC_GetSPR(&ctx, 543) == 0x22222222u);
    CHECK(PPC_GetSPR(&ctx, 560) == 0x33333333u);
    CHECK(PPC_GetSPR(&ctx, 575) == 0x44444444u);
    PPC_SetSPR(&ctx, 912, 0x3F073F07u); // GQR0 resta separato (campi: 6/3/6/3 bit)
    CHECK(PPC_GetSPR(&ctx, 912) == 0x3F073F07u && PPC_GetSPR(&ctx, 528) == 0x11111111u);
}

static void TestProgramException() {
    PPCContext ctx{};
    ctx.Reset();
    g_Memory.rfiUnwind = false;
    // Trap non preso: stato invariato.
    ctx.msr = 0x0001B032u;
    ctx.pc = 0x80004000u;
    CHECK(!PPC_Trap(&ctx, 4, 1, 2, 0x80004000u));
    CHECK(ctx.pc == 0x80004000u && ctx.srr0 == 0 && ctx.srr1 == 0 && ctx.msr == 0x0001B032u && !g_Memory.rfiUnwind);

    // Trap preso: SRR0=cia, SRR1=(MSR & 0x87C0FFFF)|0x20000, MSR pulito, ILE->LE, vettore 0x80000700.
    ctx.msr = 0x0001B032u; // ILE + EE + FP + ME + IR + DR + RI
    CHECK(PPC_Trap(&ctx, 4, 5, 5, 0x80004008u));
    CHECK(ctx.srr0 == 0x80004008u);
    CHECK(ctx.srr1 == 0x0002B032u);
    CHECK(ctx.msr == 0x00011001u);
    CHECK(ctx.pc == 0x80000700u);
    CHECK(g_Memory.rfiUnwind); // fallback senza fiber jmpbuf
    g_Memory.rfiUnwind = false;

    // MSR[IP] -> vettore 0xFFF00700; TO=0 non trappa mai.
    ctx.msr = 0x00000040u;
    CHECK(PPC_Trap(&ctx, 4, -1, -1, 0x8000400Cu));
    CHECK(ctx.srr0 == 0x8000400Cu && ctx.srr1 == 0x00020040u && ctx.msr == 0x00000040u && ctx.pc == 0xFFF00700u);
    g_Memory.rfiUnwind = false;
    ctx.msr = 0x00008000u;
    CHECK(!PPC_Trap(&ctx, 0, 0, 0, 0x80004010u));
    CHECK(ctx.msr == 0x00008000u && ctx.pc == 0xFFF00700u);
}

static void TestSprException() {
    PPCContext savedCtx = g_GameContext;
    const bool savedRfi = g_Memory.rfiUnwind;
    const uint64_t savedTbOff = g_Memory.guestTimeBaseOffset;
    const uint32_t savedWparCount = g_Memory.wparCount;
    const bool savedDecArmed = g_Memory.decArmed;
    const uint64_t savedDecStartTb = g_Memory.decStartTb;
    const uint32_t savedDecStartVal = g_Memory.decStartVal;
    PPCContext& ctx = g_GameContext;
    ctx.Reset();
    g_Memory.rfiUnwind = false;
    g_Memory.guestTimeBaseOffset = 0;
    g_Memory.wparCount = 0;

    auto clearExc = [&]() {
        g_Memory.rfiUnwind = false;
        ctx.msr = 0;
        ctx.pc = 0;
        ctx.srr0 = 0;
        ctx.srr1 = 0;
    };

    // PR=1 (utente): XER/LR/CTR sempre accessibili (fast path, nessun unwind check), TBL/TBU in lettura.
    ctx.msr = 0x00004000u;
    PPC_SetSPR(&ctx, 1, 0xAAAA0001u);
    PPC_SetSPR(&ctx, 8, 0xAAAA0008u);
    PPC_SetSPR(&ctx, 9, 0xAAAA0009u);
    CHECK(ctx.xer == 0xAAAA0001u && ctx.lr == 0xAAAA0008u && ctx.ctr == 0xAAAA0009u);
    CHECK(PPC_GetSPR(&ctx, 1, 0x80005000u) == 0xAAAA0001u);
    CHECK(PPC_GetSPR(&ctx, 8, 0x80005004u) == 0xAAAA0008u);
    CHECK(PPC_GetSPR(&ctx, 9, 0x80005008u) == 0xAAAA0009u);
    PPC_GetSPR(&ctx, 268, 0x8000500Cu);
    PPC_GetSPR(&ctx, 269, 0x80005010u);
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0);

    // Lettura utente di SPR privilegiato -> program exception PRIV.
    CHECK(PPC_GetSPR(&ctx, 18, 0x80005014u) == 0u);
    CHECK(ctx.srr0 == 0x80005014u && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(g_Memory.rfiUnwind);
    clearExc();

    // Scrittura utente di SPR privilegiato -> PRIV, nessuna modifica allo SPR (DAR).
    ctx.msr = 0x00004000u;
    ctx.dar = 0x12345678u;
    PPC_SetSPR(&ctx, 19, 0xDEADBEEFu, 0x80005018u);
    CHECK(ctx.dar == 0x12345678u);
    CHECK(ctx.srr0 == 0x80005018u && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(g_Memory.rfiUnwind);
    clearExc();

    // Scrittura utente di TBL/TBU (268/269) -> PRIV (in supervisor sarebbe ILLEGAL).
    ctx.msr = 0x00004000u;
    PPC_SetSPR(&ctx, 268, 0x11111111u, 0x8000501Cu);
    CHECK(ctx.srr0 == 0x8000501Cu && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(g_Memory.rfiUnwind);
    clearExc();

    // Supervisor: storage valido Broadway (nessuna eccezione).
    const uint32_t named[] = {18, 19, 22, 25, 26, 27, 272, 273, 274, 275, 280, 282,
                              920, 922, 923, 1008, 1009, 1011, 1017};
    for (size_t i = 0; i < sizeof(named) / sizeof(named[0]); ++i) {
        uint32_t spr = named[i];
        uint32_t val = 0x10203040u + (uint32_t)i * 0x01010101u;
        if (spr == 22) { // DEC: lettura = valore scritto meno il tempo trascorso
            PPC_SetSPR(&ctx, 22, 0x10000000u, 0x80005020u);
            CHECK(ctx.dec == 0x10000000u);
            uint32_t decNow = PPC_GetSPR(&ctx, 22, 0x80005024u);
            CHECK(decNow <= 0x10000000u && decNow > 0x0F000000u);
        } else {
            PPC_SetSPR(&ctx, spr, val, 0x80005028u);
            CHECK(PPC_GetSPR(&ctx, spr, 0x8000502Cu) == val);
        }
    }
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0);
    uint32_t batSprs[32];
    for (uint32_t i = 0; i < 16; ++i) { batSprs[i] = 528u + i; batSprs[16 + i] = 560u + i; }
    for (size_t i = 0; i < 32; ++i) {
        uint32_t val = 0xB0000000u + (uint32_t)i * 0x00010001u;
        PPC_SetSPR(&ctx, batSprs[i], val, 0x80005030u);
        CHECK(PPC_GetSPR(&ctx, batSprs[i], 0x80005034u) == val);
    }
    for (uint32_t spr = 912; spr <= 919; ++spr) {
        uint32_t val = 0x3F073F07u ^ (spr - 912u);
        PPC_SetSPR(&ctx, spr, val, 0x80005038u);
        CHECK(PPC_GetSPR(&ctx, spr, 0x8000503Cu) == val);
    }
    const uint32_t miscRanges[][2] = {{936, 944}, {951, 959}, {976, 982}, {1020, 1023}};
    uint32_t miscVals[] = {928, 935, 1012, 1013, 1014, 1015, 1018, 1019};
    uint32_t mv = 0x55667788u;
    for (uint32_t spr : miscVals) {
        PPC_SetSPR(&ctx, spr, mv, 0x80005040u);
        CHECK(PPC_GetSPR(&ctx, spr, 0x80005044u) == mv);
        mv += 0x01010101u;
    }
    for (const auto& r : miscRanges) {
        for (uint32_t spr = r[0]; spr <= r[1]; ++spr) {
            PPC_SetSPR(&ctx, spr, mv, 0x80005048u);
            CHECK(PPC_GetSPR(&ctx, spr, 0x8000504Cu) == mv);
            mv += 0x01010101u;
        }
    }
    // IABR 1010: bit 0 (TE) sempre 0 in lettura.
    PPC_SetSPR(&ctx, 1010, 0x12345679u, 0x80005050u);
    CHECK(PPC_GetSPR(&ctx, 1010, 0x80005054u) == 0x12345678u);
    // WPAR 921: bit 0 mascherato, resetta il gather pipe.
    g_Memory.wparCount = 16u;
    PPC_SetSPR(&ctx, 921, 0x12345679u, 0x80005058u);
    CHECK(ctx.wpar == 0x12345678u && g_Memory.wparCount == 0u);
    CHECK(PPC_GetSPR(&ctx, 921, 0x8000505Cu) == 0x12345678u);
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0);

    // PVR 287 read-only + ECID 924-926 costanti; scritture ignorate senza eccezione.
    CHECK(PPC_GetSPR(&ctx, 287, 0x80005060u) == 0x00087102u);
    PPC_SetSPR(&ctx, 287, 0x12345678u, 0x80005064u);
    CHECK(PPC_GetSPR(&ctx, 287, 0x80005068u) == 0x00087102u);
    CHECK(PPC_GetSPR(&ctx, 924, 0x8000506Cu) == 0x0d96e200u);
    CHECK(PPC_GetSPR(&ctx, 925, 0x80005070u) == 0x1840c00du);
    CHECK(PPC_GetSPR(&ctx, 926, 0x80005074u) == 0x82bb08e8u);
    PPC_SetSPR(&ctx, 924, 0u, 0x80005078u);
    PPC_SetSPR(&ctx, 925, 0u, 0x8000507Cu);
    PPC_SetSPR(&ctx, 926, 0u, 0x80005080u);
    CHECK(PPC_GetSPR(&ctx, 924, 0x80005084u) == 0x0d96e200u);
    CHECK(PPC_GetSPR(&ctx, 925, 0x80005088u) == 0x1840c00du);
    CHECK(PPC_GetSPR(&ctx, 926, 0x8000508Cu) == 0x82bb08e8u);
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0);

    // TBL/TBU via mfspr/mtspr (284/285) e mftb (268/269) usano il timebase guest.
    PPC_SetSPR(&ctx, 285, 0x11223344u, 0x80005090u);
    PPC_SetSPR(&ctx, 284, 0x40000000u, 0x80005094u);
    CHECK(PPC_GetSPR(&ctx, 269, 0x80005098u) == 0x11223344u);
    uint32_t lo1 = PPC_GetSPR(&ctx, 284, 0x8000509Cu);
    CHECK(lo1 >= 0x40000000u && lo1 - 0x40000000u < 0x20000000u);
    CHECK(PPC_GetTBR(&ctx, 268, 0x800050A0u) >= lo1 && PPC_GetTBR(&ctx, 268, 0x800050A4u) - lo1 < 0x20000000u);
    CHECK(PPC_GetTBR(&ctx, 269, 0x800050A8u) == 0x11223344u);
    PPC_SetSPR(&ctx, 285, 0x22334455u, 0x800050ACu);
    uint32_t lo2 = PPC_GetSPR(&ctx, 268, 0x800050B0u);
    CHECK(lo2 >= lo1 && lo2 - lo1 < 0x10000000u);
    CHECK(PPC_GetSPR(&ctx, 269, 0x800050B4u) == 0x22334455u);
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0);

    // SPR sconosciuti/riservati -> ILLEGAL (500, 544, 999, 1016), con ILE/IP/LE.
    CHECK(PPC_GetSPR(&ctx, 500, 0x800050B8u) == 0u);
    CHECK(ctx.srr0 == 0x800050B8u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(g_Memory.rfiUnwind);
    clearExc();
    PPC_SetSPR(&ctx, 999, 0x12345678u, 0x800050BCu);
    CHECK(ctx.srr0 == 0x800050BCu && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(g_Memory.rfiUnwind);
    clearExc();
    CHECK(PPC_GetSPR(&ctx, 544, 0x800050C0u) == 0u);
    CHECK(ctx.srr0 == 0x800050C0u && ctx.srr1 == 0x00080000u && g_Memory.rfiUnwind);
    clearExc();
    PPC_SetSPR(&ctx, 1016, 0u, 0x800050C4u);
    CHECK(ctx.srr0 == 0x800050C4u && ctx.srr1 == 0x00080000u && g_Memory.rfiUnwind);
    clearExc();
    ctx.msr = 0x00010040u; // ILE + IP
    CHECK(PPC_GetSPR(&ctx, 500, 0x800050C8u) == 0u);
    CHECK(ctx.srr0 == 0x800050C8u && ctx.srr1 == 0x00080040u && ctx.msr == 0x00010041u && ctx.pc == 0xFFF00700u);
    CHECK(g_Memory.rfiUnwind);
    clearExc();

    // mftb con TBR non valido -> ILLEGAL; 268/269 validi anche in user mode.
    ctx.msr = 0x00004000u;
    uint32_t lo3 = PPC_GetTBR(&ctx, 268, 0x800050CCu);
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0);
    (void)lo3;
    CHECK(PPC_GetTBR(&ctx, 300, 0x800050D0u) == 0u);
    CHECK(ctx.srr0 == 0x800050D0u && ctx.srr1 == 0x00084000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(g_Memory.rfiUnwind);
    clearExc();

    // Interprete (Step): mfspr privilegiato in user mode -> program exception PRIV senza avanzare PC.
    const uint32_t code = 0x80201000u;
    ctx.Reset();
    g_Memory.rfiUnwind = false;
    ctx.msr = 0x00004000u;
    ctx.pc = code;
    bool returned = false, branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C7202A6u, true)); // mfspr r3,18
    CHECK(returned && g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == code && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();

    // Interprete (Step): mtspr 27 in user mode -> PRIV.
    ctx.msr = 0x00004000u;
    ctx.pc = code + 4u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C9B03A6u, true)); // mtspr 27,r4
    CHECK(returned && g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == code + 4u && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();

    // Interprete (Step): mftb r3,268 in user mode -> consentito, PC avanza.
    g_Memory.WriteGuestTimeBaseHalf(285u, 0x00000007u);
    g_Memory.WriteGuestTimeBaseHalf(284u, 0x20000000u);
    ctx.msr = 0x00004000u;
    ctx.pc = code + 8u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C6C42E6u, true)); // mftb r3,268
    CHECK(!g_Memory.rfiUnwind && !returned && ctx.pc == code + 12u);
    CHECK(ctx.r[3] >= 0x20000000u && ctx.r[3] - 0x20000000u < 0x20000000u);

    g_GameContext = savedCtx;
    g_Memory.rfiUnwind = savedRfi;
    g_Memory.guestTimeBaseOffset = savedTbOff;
    g_Memory.wparCount = savedWparCount;
    g_Memory.decArmed = savedDecArmed;
    g_Memory.decStartTb = savedDecStartTb;
    g_Memory.decStartVal = savedDecStartVal;
}

static void TestEciwxEcowx() {
    PPCContext savedCtx = g_GameContext;
    const bool savedRfi = g_Memory.rfiUnwind;
    PPCContext& ctx = g_GameContext;
    ctx.Reset();
    ctx.msr = 0;
    g_Memory.rfiUnwind = false;

    const uint32_t data = 0x80200000u;
    const uint32_t code = 0x80201000u;
    const uint32_t orig = 0x11223344u;
    g_Memory.Write32(data, orig);

    auto clearExc = [&]() {
        g_Memory.rfiUnwind = false;
        ctx.msr = 0;
        ctx.pc = 0;
        ctx.srr0 = 0;
        ctx.srr1 = 0;
    };

    // EAR[E]=0: eciwx -> DSI (DSISR=EAR disabilitato), nessuna lettura RAM.
    ctx.ear = 0;
    CHECK(PPC_Eciwx(&ctx, data, code) == 0u);
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.dar == data && ctx.dsisr == PPC_DSI_EAR_DISABLED);
    CHECK(ctx.srr0 == code && ctx.srr1 == 0u && ctx.msr == 0u && ctx.pc == 0x80000600u);
    CHECK(g_Memory.Read32(data) == orig);
    clearExc();

    // EAR[E]=0: ecowx -> DSI, nessuna scrittura RAM.
    ctx.dsisr = 0;
    ctx.ear = 0;
    PPC_Ecowx(&ctx, data, 0xDEADBEEFu, code + 4u);
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.dar == data && ctx.dsisr == PPC_DSI_EAR_DISABLED);
    CHECK(ctx.srr0 == code + 4u && ctx.srr1 == 0u && ctx.msr == 0u && ctx.pc == 0x80000600u);
    CHECK(g_Memory.Read32(data) == orig);
    clearExc();

    // EAR[E]=1 allineato: accesso esterno (nessun device: read 0, write no-op), nessuna eccezione.
    ctx.ear = 0x80000000u;
    ctx.dar = 0xAAAAAAAAu;
    ctx.dsisr = 0xBBBBBBBBu;
    ctx.pc = code + 8u;
    CHECK(PPC_Eciwx(&ctx, data, code + 8u) == 0u);
    CHECK(!g_Memory.rfiUnwind && ctx.pc == code + 8u && ctx.dar == 0xAAAAAAAAu && ctx.dsisr == 0xBBBBBBBBu);
    PPC_Ecowx(&ctx, data, 0x55667788u, code + 12u);
    CHECK(!g_Memory.rfiUnwind && ctx.pc == code + 8u && g_Memory.Read32(data) == orig);

    // Disallineato con EAR[E]=1: alignment (DAR=ea, DSISR invariato).
    // ILE+IP: SRR1=MSR&0x87C0FFFF (niente ILE), MSR copia ILE->LE, vettore 0xFFF00600.
    ctx.msr = 0x00010040u;
    ctx.pc = code + 16u;
    CHECK(PPC_Eciwx(&ctx, data + 2u, code + 16u) == 0u);
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.dar == data + 2u && ctx.dsisr == 0xBBBBBBBBu);
    CHECK(ctx.srr0 == code + 16u && ctx.srr1 == 0x40u && ctx.msr == 0x00010041u && ctx.pc == 0xFFF00600u);
    clearExc();
    ctx.msr = 0x00010040u;
    ctx.dsisr = 0xCCCCCCCCu;
    ctx.ear = 0x80000000u;
    PPC_Ecowx(&ctx, data + 1u, 0x99u, code + 20u);
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.dar == data + 1u && ctx.dsisr == 0xCCCCCCCCu);
    CHECK(ctx.srr0 == code + 20u && ctx.srr1 == 0x40u && ctx.msr == 0x00010041u && ctx.pc == 0xFFF00600u);
    clearExc();

    // Interprete (Step): eciwx r3,0,r4 con EAR[E]=0 -> DSI e outReturned.
    ctx.Reset();
    g_Memory.rfiUnwind = false;
    ctx.msr = 0;
    ctx.ear = 0;
    ctx.r[4] = data;
    ctx.pc = code + 24u;
    bool returned = false, branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C60226Cu, true)); // eciwx r3,0,r4
    CHECK(returned && g_Memory.rfiUnwind);
    CHECK(ctx.dar == data && ctx.dsisr == PPC_DSI_EAR_DISABLED && ctx.r[3] == 0u);
    CHECK(ctx.srr0 == code + 24u && ctx.srr1 == 0u && ctx.msr == 0u && ctx.pc == 0x80000600u);
    clearExc();

    // Interprete (Step): ecowx r3,0,r4 con EAR[E]=0 -> DSI, nessuna scrittura.
    ctx.ear = 0;
    ctx.r[3] = 0x55667788u;
    ctx.r[4] = data;
    ctx.pc = code + 28u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C60236Cu, true)); // ecowx r3,0,r4
    CHECK(returned && g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == code + 28u && ctx.srr1 == 0u && ctx.msr == 0u && ctx.pc == 0x80000600u);
    CHECK(g_Memory.Read32(data) == orig);
    clearExc();

    // Interprete (Step): EAR[E]=1 allineati -> nessuna eccezione, PC avanza.
    ctx.ear = 0x80000000u;
    ctx.r[3] = 0x55667788u;
    ctx.r[4] = data;
    ctx.pc = code + 32u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C60226Cu, true));
    CHECK(!g_Memory.rfiUnwind && !returned && ctx.pc == code + 36u && ctx.r[3] == 0u);
    ctx.pc = code + 36u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C60236Cu, true));
    CHECK(!g_Memory.rfiUnwind && !returned && ctx.pc == code + 40u && g_Memory.Read32(data) == orig);

    g_GameContext = savedCtx;
    g_Memory.rfiUnwind = savedRfi;
}

static void TestLswx() {
    PPCContext savedCtx = g_GameContext;
    const bool savedRfi = g_Memory.rfiUnwind;
    PPCContext& ctx = g_GameContext;
    ctx.Reset();
    ctx.msr = 0;
    g_Memory.rfiUnwind = false;

    const uint32_t data = 0x80200200u;
    const uint32_t out = 0x80200240u;
    const uint32_t code = 0x80203000u;
    for (uint32_t i = 0; i < 8; ++i) g_Memory.Write8(data + i, (uint8_t)(0x10u + i));

    auto clearExc = [&]() {
        g_Memory.rfiUnwind = false;
        ctx.msr = 0;
        ctx.pc = 0;
        ctx.srr0 = 0;
        ctx.srr1 = 0;
    };

    // Helper: lswx legale con wrap r31 -> r0; low 24 bit di r0 azzerati prima dell'OR.
    ctx.r[4] = data;
    ctx.r[5] = 0;
    ctx.r[31] = 0xFFFFFFFFu;
    ctx.r[0] = 0xFFFFFFFFu;
    PPC_Lswx(&ctx, 31, 4, 5, 5, code);
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0);
    CHECK(ctx.r[31] == 0x10111213u && ctx.r[0] == 0x14000000u);

    // Helper: overlap su rA -> ILLEGAL (nessuna modifica registri).
    ctx.r[30] = 0xAAAAAAAAu;
    ctx.r[31] = data;
    ctx.r[4] = 0;
    PPC_Lswx(&ctx, 30, 31, 4, 8, code + 4u);
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.r[30] == 0xAAAAAAAAu && ctx.r[31] == data);
    CHECK(ctx.srr0 == code + 4u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();

    // Helper: wrap su r0 con campo rA=0 (letterale) -> ILLEGAL.
    ctx.r[31] = 0xBBBBBBBBu;
    ctx.r[0] = 0xCCCCCCCCu;
    ctx.r[4] = data;
    PPC_Lswx(&ctx, 31, 0, 4, 5, code + 8u);
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.r[31] == 0xBBBBBBBBu && ctx.r[0] == 0xCCCCCCCCu);
    CHECK(ctx.srr0 == code + 8u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();

    // Helper: overlap su rB -> ILLEGAL.
    ctx.r[30] = 0xDDDDDDDDu;
    ctx.r[31] = data;
    PPC_Lswx(&ctx, 30, 0, 31, 8, code + 12u);
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.r[30] == 0xDDDDDDDDu);
    CHECK(ctx.srr0 == code + 12u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();

    // Helper: count=0 -> nessun registro caricato, nessun controllo overlap.
    ctx.r[4] = data;
    PPC_Lswx(&ctx, 4, 4, 4, 0, code + 16u);
    CHECK(!g_Memory.rfiUnwind && ctx.r[4] == data);

    // Interprete: lswx legale (XER alto ignorato, maschera 0x7F).
    ctx.Reset();
    ctx.msr = 0;
    ctx.pc = code + 20u;
    ctx.r[4] = data;
    ctx.r[5] = 0;
    ctx.xer = 0x80000005u;
    ctx.r[30] = 0xFFFFFFFFu;
    ctx.r[31] = 0xFFFFFFFFu;
    bool returned = false, branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7FC0242Au, true)); // lswx r30,0,r4
    CHECK(!returned && !g_Memory.rfiUnwind && !branched && ctx.pc == code + 24u);
    CHECK(ctx.r[30] == 0x10111213u && ctx.r[31] == 0x14000000u);

    // Interprete: lswx con overlap su rA -> ILLEGAL, outReturned=true.
    ctx.pc = code + 24u;
    ctx.r[31] = data;
    ctx.r[4] = 0;
    ctx.xer = 8;
    ctx.r[30] = 0xEEEEEEEEu;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7FDF242Au, true)); // lswx r30,r31,r4
    CHECK(returned && g_Memory.rfiUnwind);
    CHECK(ctx.r[30] == 0xEEEEEEEEu);
    CHECK(ctx.srr0 == code + 24u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();

    // Interprete: lswi non supportata dal decoder (rD == rA) -> program exception ILLEGAL.
    ctx.Reset();
    ctx.msr = 0;
    g_Memory.rfiUnwind = false;
    ctx.pc = code + 28u;
    ctx.r[30] = data;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7FDE24AAu, true)); // lswi r30,r30,4
    CHECK(returned && g_Memory.rfiUnwind && ctx.r[30] == data);
    CHECK(ctx.srr0 == code + 28u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();

    // Interprete: lswi valida (rD != rA) carica le word da ea = (rA ? rA : 0) + disp.
    ctx.Reset();
    ctx.msr = 0;
    g_Memory.rfiUnwind = false;
    ctx.pc = code + 28u;
    ctx.r[4] = data;
    ctx.r[30] = 0;
    ctx.r[31] = 0;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7FC424AAu, true)); // lswi r30,r4,4
    CHECK(!returned && !g_Memory.rfiUnwind && !branched && ctx.pc == code + 32u);
    CHECK(ctx.r[30] == 0x10111213u && ctx.r[31] == 0u);

    // Interprete: stswx non ha controllo overlap (rS == rA): scrive da ea pre-calcolato.
    ctx.pc = code + 32u;
    ctx.r[30] = out;
    ctx.r[31] = 0;
    ctx.xer = 8;
    g_Memory.Write32(out, 0u);
    g_Memory.Write32(out + 4, 0xDEADBEEFu);
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7FDEFD2Au, true)); // stswx r30,r30,r31
    CHECK(!returned && !g_Memory.rfiUnwind && !branched && ctx.pc == code + 36u);
    CHECK(g_Memory.Read32(out) == out && g_Memory.Read32(out + 4) == 0u);

    g_GameContext = savedCtx;
    g_Memory.rfiUnwind = savedRfi;
}

static void TestRfiDcbiPriv() {
    PPCContext savedCtx = g_GameContext;
    const bool savedRfi = g_Memory.rfiUnwind;
    const bool savedDeliveringIrq = g_Memory.deliveringIrq;
    const uint32_t savedDeliveringIrqPc = g_Memory.deliveringIrqPc;
    const bool savedInSyscall = g_Memory.inSystemCall;
    const uint32_t savedSyscallReturnPc = g_Memory.syscallReturnPc;
    const uint32_t savedActiveThread = g_Memory.activeGuestThread;
    PPCContext& ctx = g_GameContext;
    ctx.Reset();
    ctx.msr = 0;
    g_Memory.rfiUnwind = false;

    auto clearExc = [&]() {
        g_Memory.rfiUnwind = false;
        ctx.msr = 0;
        ctx.pc = 0;
        ctx.srr0 = 0;
        ctx.srr1 = 0;
    };

    // rfi utente (PR=1) -> program exception PRIV al PC dell'rfi; SRR0/SRR1 non caricati.
    ctx.msr = 0x00004000u;
    ctx.srr0 = 0x80200000u;
    ctx.srr1 = 0x00009032u;
    PPC_HandleRfi(&ctx, 0x80201000u);
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == 0x80201000u && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();

    // rfi utente con ILE+IP: vettore 0xFFF00700, SRR1 senza ILE, ILE->LE.
    ctx.msr = 0x00014040u;
    ctx.srr0 = 0x80200010u;
    ctx.srr1 = 0x00009032u;
    PPC_HandleRfi(&ctx, 0x80201004u);
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == 0x80201004u && ctx.srr1 == 0x00044040u && ctx.msr == 0x00010041u && ctx.pc == 0xFFF00700u);
    clearExc();

    // rfi supervisore: carica MSR/PC da SRR1/SRR0, nessuna eccezione.
    ctx.msr = 0;
    ctx.srr0 = 0x80202000u;
    ctx.srr1 = 0x00009032u;
    g_Memory.rfiUnwind = false;
    PPC_HandleRfi(&ctx, 0x80201008u);
    CHECK(!g_Memory.rfiUnwind && ctx.msr == 0x00009032u && ctx.pc == 0x80202000u);

    // dcbi: utente -> program exception PRIV; supervisore -> nop.
    ctx.msr = 0x00004000u;
    CHECK(PPC_Dcbi(&ctx, 0x80203000u));
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == 0x80203000u && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();
    CHECK(!PPC_Dcbi(&ctx, 0x80203004u));
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0u);

    // Interprete (Step): rfi utente -> PRIV e outReturned.
    ctx.Reset();
    ctx.msr = 0x00004000u;
    ctx.srr0 = 0x80204000u;
    ctx.srr1 = 0x00009032u;
    ctx.pc = 0x80205000u;
    g_Memory.rfiUnwind = false;
    bool returned = false, branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x4C000064u, true)); // rfi
    CHECK(returned && g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == 0x80205000u && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();

    // Interprete (Step): dcbi utente -> PRIV e outReturned; supervisore -> nop.
    ctx.msr = 0x00004000u;
    ctx.pc = 0x80205004u;
    g_Memory.rfiUnwind = false;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C0003ACu, true)); // dcbi r0,r0
    CHECK(returned && g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == 0x80205004u && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();
    ctx.msr = 0;
    ctx.pc = 0x80205008u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C0003ACu, true));
    CHECK(!returned && !g_Memory.rfiUnwind && ctx.pc == 0x8020500Cu);

    g_GameContext = savedCtx;
    g_Memory.rfiUnwind = savedRfi;
    g_Memory.deliveringIrq = savedDeliveringIrq;
    g_Memory.deliveringIrqPc = savedDeliveringIrqPc;
    g_Memory.inSystemCall = savedInSyscall;
    g_Memory.syscallReturnPc = savedSyscallReturnPc;
    g_Memory.activeGuestThread = savedActiveThread;
}

static void TestDcbzL() {
    PPCContext savedCtx = g_GameContext;
    const bool savedRfi = g_Memory.rfiUnwind;
    PPCContext& ctx = g_GameContext;
    ctx.Reset();
    ctx.msr = 0;
    g_Memory.rfiUnwind = false;

    const uint32_t base = 0x80204000u; // blocco allineato 32B
    const uint32_t ea = base + 13u;    // non allineato: blocco = base..base+31
    const uint32_t code = 0x80205000u;
    const uint32_t slot = (base >> 5) & 511u;

    auto fillBlock = [&](uint32_t addr, uint8_t v) {
        for (uint32_t i = 0; i < 32; ++i) g_Memory.Write8(addr + i, v);
    };
    auto blockZeroed = [&](uint32_t addr) {
        for (uint32_t i = 0; i < 32; ++i) {
            if (g_Memory.Read8(addr + i) != 0) return false;
        }
        return true;
    };
    auto clearExc = [&]() {
        g_Memory.rfiUnwind = false;
        ctx.msr = 0;
        ctx.pc = 0;
        ctx.srr0 = 0;
        ctx.srr1 = 0;
    };

    // PR=1: program exception PRIV prima di LCE/cache; memoria e locked cache intatte.
    fillBlock(base, 0xAAu);
    ctx.msr = 0x00004000u;
    ctx.hid2 = PPC_HID2_LCE;
    CHECK(PPC_DcbzL(&ctx, ea, code));
    CHECK(g_Memory.rfiUnwind);
    CHECK(!blockZeroed(base));
    CHECK(ctx.srr0 == code && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(ctx.hid2 == PPC_HID2_LCE && !ctx.lockedCacheValid[slot]);
    clearExc();

    // HID2[LCE]=0: program exception ILLEGAL; memoria e locked cache intatte.
    ctx.msr = 0;
    ctx.hid2 = 0;
    fillBlock(base, 0xAAu);
    CHECK(PPC_DcbzL(&ctx, ea, code + 4u));
    CHECK(g_Memory.rfiUnwind);
    CHECK(!blockZeroed(base));
    CHECK(ctx.srr0 == code + 4u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(!ctx.lockedCacheValid[slot]);
    clearExc();

    // Primo accesso (miss) con LCE+DCHEE+EE+ME: registra il tag, azzera 32B, nessuna eccezione.
    ctx.msr = 0x00009032u; // EE+ME+IR+DR+RI
    ctx.hid2 = PPC_HID2_LCE | PPC_HID2_DCHEE;
    fillBlock(base, 0xAAu);
    g_Memory.Write8(base - 1u, 0x11u);
    g_Memory.Write8(base + 32u, 0x22u);
    CHECK(!PPC_DcbzL(&ctx, ea, code + 8u));
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0u);
    CHECK(blockZeroed(base) && g_Memory.Read8(base - 1u) == 0x11u && g_Memory.Read8(base + 32u) == 0x22u);
    CHECK(ctx.lockedCacheValid[slot] && ctx.lockedCacheTag[slot] == base);
    CHECK(ctx.hid2 == (PPC_HID2_LCE | PPC_HID2_DCHEE));

    // Collisione di slot (stesso indice, tag diverso): miss, non hit.
    const uint32_t base2 = base + (512u << 5);
    fillBlock(base2, 0xBBu);
    CHECK(!PPC_DcbzL(&ctx, base2, code + 12u));
    CHECK(!g_Memory.rfiUnwind && blockZeroed(base2));
    CHECK(ctx.lockedCacheValid[slot] && ctx.lockedCacheTag[slot] == base2);
    CHECK(ctx.hid2 == (PPC_HID2_LCE | PPC_HID2_DCHEE));
    // Il blocco originale e' ora un miss (tag sostituito): azzera e registra, nessun DCHERR.
    fillBlock(base, 0xCCu);
    CHECK(!PPC_DcbzL(&ctx, ea, code + 16u));
    CHECK(!g_Memory.rfiUnwind && blockZeroed(base));
    CHECK(ctx.lockedCacheTag[slot] == base && ctx.hid2 == (PPC_HID2_LCE | PPC_HID2_DCHEE));

    // Primo hit con DCHEE+EE+ME: DCHERR + machine check; il blocco viene comunque azzerato.
    fillBlock(base, 0x55u);
    CHECK(PPC_DcbzL(&ctx, ea, code + 20u));
    CHECK(g_Memory.rfiUnwind);
    CHECK(blockZeroed(base));
    CHECK(ctx.hid2 == (PPC_HID2_LCE | PPC_HID2_DCHEE | PPC_HID2_DCHERR));
    CHECK(ctx.srr0 == code + 20u && ctx.srr1 == 0x00209032u && ctx.msr == 0u && ctx.pc == 0x80000200u);
    clearExc();

    // Hit successivo (DCHERR gia' presente): nessun secondo machine check, azzera sempre.
    fillBlock(base, 0x66u);
    ctx.msr = 0x00009032u;
    CHECK(!PPC_DcbzL(&ctx, ea, code + 24u));
    CHECK(!g_Memory.rfiUnwind && blockZeroed(base));
    CHECK(ctx.hid2 == (PPC_HID2_LCE | PPC_HID2_DCHEE | PPC_HID2_DCHERR));

    // Primo hit con DCHEE ma EE=0: DCHERR senza machine check.
    ctx.hid2 = PPC_HID2_LCE | PPC_HID2_DCHEE;
    ctx.msr = 0x00001000u; // ME senza EE
    fillBlock(base, 0x77u);
    CHECK(!PPC_DcbzL(&ctx, ea, code + 28u));
    CHECK(!g_Memory.rfiUnwind && blockZeroed(base));
    CHECK(ctx.hid2 == (PPC_HID2_LCE | PPC_HID2_DCHEE | PPC_HID2_DCHERR));

    // Primo hit con DCHEE ma ME=0: DCHERR senza machine check.
    ctx.hid2 = PPC_HID2_LCE | PPC_HID2_DCHEE;
    ctx.msr = 0x00008000u; // EE senza ME
    fillBlock(base, 0x88u);
    CHECK(!PPC_DcbzL(&ctx, ea, code + 32u));
    CHECK(!g_Memory.rfiUnwind && blockZeroed(base));
    CHECK(ctx.hid2 == (PPC_HID2_LCE | PPC_HID2_DCHEE | PPC_HID2_DCHERR));

    // Primo hit con DCHEE=0: DCHERR senza machine check (anche con EE+ME).
    ctx.hid2 = PPC_HID2_LCE;
    ctx.msr = 0x00009032u;
    fillBlock(base, 0x99u);
    CHECK(!PPC_DcbzL(&ctx, ea, code + 36u));
    CHECK(!g_Memory.rfiUnwind && blockZeroed(base));
    CHECK(ctx.hid2 == (PPC_HID2_LCE | PPC_HID2_DCHERR));

    // Machine check con ILE+IP: vettore 0xFFF00200, ILE->LE, ME/EE azzerati, IP conservato.
    ctx.hid2 = PPC_HID2_LCE | PPC_HID2_DCHEE;
    ctx.msr = 0x00019072u; // ILE+EE+ME+IP+IR+DR+RI
    fillBlock(base, 0x44u);
    CHECK(PPC_DcbzL(&ctx, ea, code + 40u));
    CHECK(g_Memory.rfiUnwind && blockZeroed(base));
    CHECK(ctx.hid2 == (PPC_HID2_LCE | PPC_HID2_DCHEE | PPC_HID2_DCHERR));
    CHECK(ctx.srr0 == code + 40u && ctx.srr1 == 0x00209072u && ctx.msr == 0x00010041u && ctx.pc == 0xFFF00200u);
    clearExc();

    // Interprete (Step): dcbz_l valido (miss) in supervisore, rA=0 -> ea=rB.
    ctx.Reset();
    ctx.msr = 0;
    g_Memory.rfiUnwind = false;
    ctx.hid2 = PPC_HID2_LCE;
    ctx.r[5] = base;
    fillBlock(base, 0xEEu);
    bool returned = false, branched = false;
    ctx.pc = code + 44u;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x10002FECu, true)); // dcbz_l 0,0,r5
    CHECK(!returned && !g_Memory.rfiUnwind && !branched && ctx.pc == code + 48u);
    CHECK(blockZeroed(base) && ctx.lockedCacheValid[slot] && ctx.lockedCacheTag[slot] == base);

    // Interprete (Step): hit -> machine check e outReturned.
    fillBlock(base, 0xDDu);
    ctx.hid2 = PPC_HID2_LCE | PPC_HID2_DCHEE;
    ctx.msr = 0x00009032u;
    ctx.pc = code + 48u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x10002FECu, true));
    CHECK(returned && g_Memory.rfiUnwind && blockZeroed(base));
    CHECK(ctx.srr0 == code + 48u && ctx.srr1 == 0x00209032u && ctx.msr == 0u && ctx.pc == 0x80000200u);
    clearExc();

    // Interprete (Step): PR=1 -> PRIV e outReturned; LCE=0 -> ILLEGAL e outReturned.
    ctx.msr = 0x00004000u;
    ctx.hid2 = PPC_HID2_LCE;
    ctx.pc = code + 52u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x10032FECu, true)); // dcbz_l 0,r3,r5
    CHECK(returned && g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == code + 52u && ctx.srr1 == 0x00044000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();
    ctx.msr = 0;
    ctx.hid2 = 0;
    ctx.pc = code + 56u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x10002FECu, true));
    CHECK(returned && g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == code + 56u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();

    g_Memory.Write8(base - 1u, 0u);
    g_Memory.Write8(base + 32u, 0u);
    g_GameContext = savedCtx;
    g_Memory.rfiUnwind = savedRfi;
}

static void TestFpUnavailable() {
    PPCContext savedCtx = g_GameContext;
    const bool savedRfi = g_Memory.rfiUnwind;
    PPCContext& ctx = g_GameContext;
    ctx.Reset();
    ctx.msr = 0;
    g_Memory.rfiUnwind = false;

    const uint32_t code = 0x80206000u;
    auto clearExc = [&]() {
        g_Memory.rfiUnwind = false;
        ctx.msr = 0;
        ctx.pc = 0;
        ctx.srr0 = 0;
        ctx.srr1 = 0;
    };

    // MSR[FP]=1: nessuna eccezione, stato invariato.
    ctx.msr = 0x2000u;
    ctx.pc = code + 8u;
    ctx.srr0 = 0x11111111u;
    ctx.srr1 = 0x22222222u;
    CHECK(PPC_FpAvailable(&ctx, code));
    CHECK(!g_Memory.rfiUnwind && ctx.msr == 0x2000u && ctx.pc == code + 8u &&
          ctx.srr0 == 0x11111111u && ctx.srr1 == 0x22222222u);

    // MSR[FP]=0 con ILE+IP: vettore 0xFFF00800, SRR1=MSR&0x87C0FFFF, MSR epurato + LE.
    const uint32_t oldMsr = 0x0005D077u; // POW+ILE+EE+PR+ME+IP+IR+DR+PM+RI+LE
    ctx.msr = oldMsr;
    ctx.pc = code + 20u;
    ctx.srr0 = 0;
    ctx.srr1 = 0;
    CHECK(!PPC_FpAvailable(&ctx, code + 12u));
    CHECK(g_Memory.rfiUnwind);
    CHECK(ctx.srr0 == code + 12u && ctx.srr1 == (oldMsr & 0x87C0FFFFu));
    CHECK(ctx.msr == ((oldMsr & ~0x04EF37u) | 1u) && ctx.pc == 0xFFF00800u);
    clearExc();

    // MSR[FP]=0 senza IP/ILE: vettore 0x80000800, LE=0.
    ctx.msr = 0x00004000u; // PR
    CHECK(!PPC_FpAvailable(&ctx, code + 16u));
    CHECK(g_Memory.rfiUnwind && ctx.srr0 == code + 16u && ctx.srr1 == 0x00004000u &&
          ctx.msr == 0u && ctx.pc == 0x80000800u);
    clearExc();

    // Interprete (Step): lfs con FP=0 -> eccezione e registro FP invariato.
    const uint32_t base = 0x80208000u;
    g_Memory.Write32(base, 0x3FC00000u); // 1.5f
    g_Memory.Write32(base + 4u, 0x40200000u); // 2.5f
    ctx.Reset();
    ctx.msr = 0;
    g_Memory.rfiUnwind = false;
    ctx.r[3] = base;
    ctx.f[1].d = 7.25;
    ctx.f[1].ps[0] = ctx.f[1].ps[1] = 7.25f;
    ctx.pc = code + 20u;
    bool returned = false, branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xC0230000u, true)); // lfs f1,0(r3)
    CHECK(returned && g_Memory.rfiUnwind && !branched);
    CHECK(ctx.srr0 == code + 20u && ctx.srr1 == 0u && ctx.msr == 0u && ctx.pc == 0x80000800u);
    CHECK(ctx.f[1].d == 7.25 && ctx.f[1].ps[0] == 7.25f && ctx.f[1].ps[1] == 7.25f);
    clearExc();

    // lfsu con FP=0: rA invariato (nessun effetto prima dell'eccezione).
    ctx.r[3] = base;
    ctx.f[1].d = 3.5;
    ctx.pc = code + 24u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xC4230004u, true)); // lfsu f1,4(r3)
    CHECK(returned && g_Memory.rfiUnwind && ctx.r[3] == base &&
          ctx.srr0 == code + 24u && ctx.pc == 0x80000800u && ctx.f[1].d == 3.5);
    clearExc();

    // stfs/stfiwx con FP=0: memoria invariata.
    const uint32_t outAddr = base + 0x20u;
    g_Memory.Write32(outAddr, 0xDEADBEEFu);
    ctx.r[3] = outAddr;
    ctx.f[1].d = 9.0;
    ctx.pc = code + 28u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xD0230000u, true)); // stfs f1,0(r3)
    CHECK(returned && g_Memory.rfiUnwind && g_Memory.Read32(outAddr) == 0xDEADBEEFu &&
          ctx.srr0 == code + 28u && ctx.pc == 0x80000800u);
    clearExc();

    ctx.r[3] = 0;
    ctx.r[4] = outAddr;
    ctx.pc = code + 32u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C2327AEu, true)); // stfiwx f1,r3,r4
    CHECK(returned && g_Memory.rfiUnwind && g_Memory.Read32(outAddr) == 0xDEADBEEFu &&
          ctx.srr0 == code + 32u && ctx.pc == 0x80000800u);
    clearExc();

    // fadd (op63), ps_add (op4), psq_l (op56) con FP=0: destinazione invariata.
    ctx.f[1].d = 11.0; ctx.f[1].ps[0] = ctx.f[1].ps[1] = 11.0f;
    ctx.pc = code + 36u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xFC22182Au, true)); // fadd f1,f2,f3
    CHECK(returned && g_Memory.rfiUnwind && ctx.pc == 0x80000800u && ctx.srr0 == code + 36u &&
          ctx.f[1].d == 11.0 && ctx.f[1].ps[0] == 11.0f);
    clearExc();

    ctx.f[1].d = 12.0; ctx.f[1].ps[0] = ctx.f[1].ps[1] = 12.0f;
    ctx.pc = code + 40u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x1022182Au, true)); // ps_add f1,f2,f3,f4
    CHECK(returned && g_Memory.rfiUnwind && ctx.pc == 0x80000800u && ctx.srr0 == code + 40u &&
          ctx.f[1].d == 12.0 && ctx.f[1].ps[1] == 12.0f);
    clearExc();

    ctx.r[3] = base;
    ctx.f[1].d = 13.0; ctx.f[1].ps[0] = ctx.f[1].ps[1] = 13.0f;
    ctx.pc = code + 44u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xE0230000u, true)); // psq_l f1,0(r3),0,0
    CHECK(returned && g_Memory.rfiUnwind && ctx.pc == 0x80000800u && ctx.srr0 == code + 44u &&
          ctx.f[1].d == 13.0 && ctx.f[1].ps[0] == 13.0f);
    clearExc();

    // Con MSR[FP]=1 l'istruzione viene eseguita.
    ctx.msr = 0x2000u;
    ctx.hid2 = PPC_HID2_PSE | PPC_HID2_LSQE;
    ctx.pc = code + 48u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xE0230000u, true)); // psq_l
    CHECK(!returned && !g_Memory.rfiUnwind && ctx.pc == code + 52u &&
          ctx.f[1].ps[0] == 1.5f && ctx.f[1].ps[1] == 2.5f && ctx.f[1].d == 1.5);

    ctx.f[1].d = 0.0; ctx.f[1].ps[0] = ctx.f[1].ps[1] = 0.0f;
    ctx.r[3] = base;
    ctx.pc = code + 52u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xC0230000u, true)); // lfs
    CHECK(!returned && !g_Memory.rfiUnwind && ctx.pc == code + 56u &&
          ctx.f[1].d == 1.5 && ctx.f[1].ps[0] == 1.5f && ctx.f[1].ps[1] == 1.5f);

    ctx.f[1].d = 0.0; ctx.f[1].ps[0] = ctx.f[1].ps[1] = 0.0f;
    ctx.f[2].d = 2.0; ctx.f[3].d = 3.5;
    ctx.pc = code + 56u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xFC22182Au, true)); // fadd
    CHECK(!returned && !g_Memory.rfiUnwind && ctx.pc == code + 60u &&
          ctx.f[1].d == 5.5 && ctx.f[1].ps[0] == 5.5f);

    ctx.f[1].d = 0.0; ctx.f[1].ps[0] = ctx.f[1].ps[1] = 0.0f;
    ctx.f[2].ps[0] = 1.0f; ctx.f[2].ps[1] = 2.0f;
    ctx.f[3].ps[0] = 10.0f; ctx.f[3].ps[1] = 20.0f;
    ctx.pc = code + 60u;
    returned = false; branched = false;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x1022182Au, true)); // ps_add
    CHECK(!returned && !g_Memory.rfiUnwind && ctx.pc == code + 64u &&
          ctx.f[1].ps[0] == 11.0f && ctx.f[1].ps[1] == 22.0f && ctx.f[1].d == 11.0);

    g_GameContext = savedCtx;
    g_Memory.rfiUnwind = savedRfi;
}

static void TestReservation() {
    PPCContext saved = g_GameContext;
    PPCContext& ctx = g_GameContext;
    ctx.Reset();
    ctx.msr = 0;
    const uint32_t data = 0x80200000u;
    const uint32_t code = 0x80201000u;
    g_Memory.Write32(data, 0x11223344u);
    bool returned = false, branched = false;
    ctx.r[4] = data;
    ctx.pc = code;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C602028u, true)); // lwarx r3,0,r4
    CHECK(ctx.r[3] == 0x11223344u && ctx.reserved && ctx.reserveAddr == data && ctx.pc == code + 4);
    g_Memory.Write32(data + 64, 0xAAAAAAAAu); // altra cache line: riserva intatta
    CHECK(ctx.reserved);
    g_Memory.Write32(data + 4, 0xBBBBBBBBu); // stessa line: riserva invalidata
    CHECK(!ctx.reserved);
    ctx.reserved = true; ctx.reserveAddr = data;
    g_Memory.Write8(data + 31, 0x5Au); // store 8-bit stessa line
    CHECK(!ctx.reserved);
    ctx.reserved = true; ctx.reserveAddr = data;
    g_Memory.Write32(data ^ 0x40000000u, 0xCCCCCCCCu); // alias cached: stessa line
    CHECK(!ctx.reserved);

    // stwcx. con riserva valida: scrive e CR0[EQ]=1 (+SO da XER).
    ctx.r[3] = 0x55667788u; ctx.xer = 0x80000000u; ctx.cr = 0;
    ctx.reserved = true; ctx.reserveAddr = data;
    ctx.pc = code + 4;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C60212Du, true)); // stwcx. r3,0,r4
    CHECK(!ctx.reserved && g_Memory.Read32(data) == 0x55667788u && ctx.GetCRField(0) == 3u);

    // stwcx. senza riserva: nessun store, CR0[EQ]=0.
    ctx.r[3] = 0xDEADBEEFu; ctx.xer = 0; ctx.cr = 0; ctx.reserved = false;
    ctx.pc = code + 8;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C60212Du, true));
    CHECK(g_Memory.Read32(data) == 0x55667788u && ctx.GetCRField(0) == 0u);

    // stwcx. con indirizzo diverso dalla riserva: fallisce senza store.
    ctx.r[3] = 0xDEADBEEFu; ctx.cr = 0; ctx.reserved = true; ctx.reserveAddr = data + 4;
    ctx.pc = code + 12;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x7C60212Du, true));
    CHECK(g_Memory.Read32(data) == 0x55667788u && ctx.GetCRField(0) == 0u && ctx.reserved);
    g_GameContext = saved;
}

static void TestPixelEngineCtrl() {
    const uint16_t saved = g_Memory.gx.peStatus;
    g_Memory.gx.peStatus = 0;
    CHECK(g_Memory.HandleMMIO_Read(0xCC00100A) == 0u);
    g_Memory.gx.peStatus |= 0x0004u; // token pending, enable off
    g_Memory.HandleMMIO_Write(0xCC00100A, 0x0000u);
    CHECK((g_Memory.ComputePiIntSr() & 0x200u) == 0u);
    g_Memory.HandleMMIO_Write(0xCC00100A, 0x0001u); // abilita token
    CHECK(g_Memory.HandleMMIO_Read(0xCC00100A) == 0x0001u); // pending bit 2 non leggibile
    CHECK((g_Memory.ComputePiIntSr() & 0x200u) != 0u);
    g_Memory.HandleMMIO_Write(0xCC00100A, 0x0005u); // ack token, enable preservato
    CHECK(g_Memory.HandleMMIO_Read(0xCC00100A) == 0x0001u);
    CHECK((g_Memory.ComputePiIntSr() & 0x200u) == 0u);
    g_Memory.gx.peStatus |= 0x0008u; // finish pending
    CHECK((g_Memory.ComputePiIntSr() & 0x400u) == 0u);
    g_Memory.HandleMMIO_Write(0xCC00100A, 0x0003u); // abilita entrambi senza ack
    CHECK(g_Memory.HandleMMIO_Read(0xCC00100A) == 0x0003u);
    CHECK((g_Memory.ComputePiIntSr() & 0x400u) != 0u);
    g_Memory.HandleMMIO_Write(0xCC00100A, 0x000Cu); // ack entrambi, disabilita
    CHECK(g_Memory.HandleMMIO_Read(0xCC00100A) == 0x0000u);
    CHECK((g_Memory.ComputePiIntSr() & 0x600u) == 0u);
    g_Memory.gx.peStatus = saved;
}

static void TestPsqRfiAndEncodingParity() {
    PPCContext savedCtx = g_GameContext;
    const bool savedRfi = g_Memory.rfiUnwind;
    PPCContext& ctx = g_GameContext;
    ctx.Reset();
    g_Memory.rfiUnwind = false;

    auto clearExc = [&]() {
        g_Memory.rfiUnwind = false;
        ctx.msr = 0;
        ctx.pc = 0;
        ctx.srr0 = 0;
        ctx.srr1 = 0;
        ctx.dar = 0;
        ctx.dsisr = 0;
    };
    auto fillBlock = [&](uint32_t addr, uint8_t v) {
        for (uint32_t i = 0; i < 32; ++i) g_Memory.Write8(addr + i, v);
    };
    auto blockIs = [&](uint32_t addr, uint8_t v) {
        for (uint32_t i = 0; i < 32; ++i) {
            if (g_Memory.Read8(addr + i) != v) return false;
        }
        return true;
    };

    // PPC_ExceptionMsr: ILE -> LE, LE spento senza ILE, POW azzerato, ME preservato.
    CHECK(PPC_ExceptionMsr(0x0001D077u) == ((0x0001D077u & ~0x04EF37u) | 1u));
    CHECK((PPC_ExceptionMsr(0x0001D077u) & 0x00010001u) == 0x00010001u);
    CHECK((PPC_ExceptionMsr(0x00000001u) & 1u) == 0u);
    CHECK((PPC_ExceptionMsr(0x00043000u) & 0x00040000u) == 0u);

    // rfi: srr0 mascherato a parola, srr1 mascherato con 0x87C0FFFF, bit fuori maschera preservati.
    ctx.Reset();
    ctx.msr = 0x0020A000u; // bit fuori maschera + EE/FP dentro maschera
    ctx.srr0 = 0x80202003u;
    ctx.srr1 = 0x04009032u;
    g_Memory.rfiUnwind = false;
    PPC_HandleRfi(&ctx, 0x80220000u);
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0x80202000u && ctx.msr == 0x04209032u);

    // rfi: POW (sia in MSR sia in SRR1) viene sempre azzerato.
    ctx.Reset();
    ctx.msr = 0x00042000u;
    ctx.srr0 = 0x80202008u;
    ctx.srr1 = 0x00043000u;
    g_Memory.rfiUnwind = false;
    PPC_HandleRfi(&ctx, 0x80220000u);
    CHECK(!g_Memory.rfiUnwind && ctx.pc == 0x80202008u && ctx.msr == 0x00003000u);

    const uint32_t base = 0x80210000u;
    const uint32_t pc = 0x80220000u;
    ctx.Reset();
    ctx.gqr[0].SetRaw((4u << 16) | 4u); // u8 load/store
    ctx.gqr[1].SetRaw(1u << 16);        // l_type invalido
    ctx.gqr[2].SetRaw(1u);              // s_type invalido
    ctx.gqr[3].SetRaw(0u);              // float load/store

    // PSE mancante: load/store, diretto e indicizzato -> ILLEGAL; stato e memoria invariati.
    for (int i = 0; i < 4; ++i) {
        clearExc();
        ctx.hid2 = PPC_HID2_LSQE;
        ctx.f[1].ps[0] = 7.0f; ctx.f[1].ps[1] = 8.0f; ctx.f[1].d = 7.0;
        g_Memory.Write8(base, 0xAB); g_Memory.Write8(base + 1, 0xCD);
        const bool indexed = (i & 1) != 0;
        const bool store = (i & 2) != 0;
        const uint32_t at = pc + (uint32_t)i * 4u;
        const bool exc = store ? QuantizeStore(&ctx, 1, base, false, 0, indexed, at)
                               : DequantizeLoad(&ctx, 1, base, false, 0, indexed, at);
        CHECK(exc && g_Memory.rfiUnwind);
        CHECK(ctx.srr0 == at && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
        CHECK(ctx.f[1].ps[0] == 7.0f && ctx.f[1].ps[1] == 8.0f && ctx.f[1].d == 7.0);
        CHECK(g_Memory.Read8(base) == 0xAB && g_Memory.Read8(base + 1) == 0xCD);
    }

    // LSQE mancante: solo le forme dirette sono ILLEGAL; PSE da solo abilita le indicizzate.
    clearExc();
    ctx.hid2 = PPC_HID2_PSE;
    CHECK(DequantizeLoad(&ctx, 1, base, false, 0, false, pc + 16u));
    CHECK(g_Memory.rfiUnwind && ctx.srr0 == pc + 16u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    clearExc();
    ctx.hid2 = PPC_HID2_PSE;
    g_Memory.Write8(base + 2, 0xEF); g_Memory.Write8(base + 3, 0xF0);
    CHECK(QuantizeStore(&ctx, 1, base + 2, false, 0, false, pc + 20u));
    CHECK(g_Memory.rfiUnwind && ctx.srr0 == pc + 20u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(g_Memory.Read8(base + 2) == 0xEF && g_Memory.Read8(base + 3) == 0xF0);

    clearExc();
    ctx.hid2 = PPC_HID2_PSE;
    g_Memory.Write8(base + 4, 13); g_Memory.Write8(base + 5, 17);
    ctx.f[2].ps[0] = 1.0f; ctx.f[2].ps[1] = 2.0f; ctx.f[2].d = 1.0;
    CHECK(!DequantizeLoad(&ctx, 2, base + 4, false, 0, true, pc + 24u));
    CHECK(!g_Memory.rfiUnwind && ctx.f[2].ps[0] == 13.0f && ctx.f[2].ps[1] == 17.0f && ctx.f[2].d == 13.0);
    g_Memory.Write8(base + 6, 0xEE); g_Memory.Write8(base + 7, 0xDD);
    ctx.f[2].ps[0] = 21.0f; ctx.f[2].ps[1] = 33.0f;
    CHECK(!QuantizeStore(&ctx, 2, base + 6, false, 0, true, pc + 28u));
    CHECK(!g_Memory.rfiUnwind && g_Memory.Read8(base + 6) == 21 && g_Memory.Read8(base + 7) == 33);

    // Tipo GQR invalido -> program exception ILLEGAL (nessun effetto su destinazione/memoria/DAR).
    clearExc();
    ctx.hid2 = PPC_HID2_PSE | PPC_HID2_LSQE;
    ctx.f[1].ps[0] = 5.0f; ctx.f[1].ps[1] = 6.0f; ctx.f[1].d = 5.0;
    ctx.dar = 0xDEADBEEFu;
    CHECK(DequantizeLoad(&ctx, 1, base, false, 1, false, pc + 32u));
    CHECK(g_Memory.rfiUnwind && ctx.srr0 == pc + 32u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(ctx.dar == 0xDEADBEEFu && ctx.f[1].ps[0] == 5.0f && ctx.f[1].ps[1] == 6.0f && ctx.f[1].d == 5.0);
    clearExc();
    ctx.hid2 = PPC_HID2_PSE | PPC_HID2_LSQE;
    g_Memory.Write8(base + 8, 0x5A); g_Memory.Write8(base + 9, 0xA5);
    CHECK(QuantizeStore(&ctx, 1, base + 8, false, 2, true, pc + 36u));
    CHECK(g_Memory.rfiUnwind && ctx.srr0 == pc + 36u && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    CHECK(g_Memory.Read8(base + 8) == 0x5A && g_Memory.Read8(base + 9) == 0xA5);

    // Tipo 0 non allineato -> alignment (DAR=ea, vettore 0x600, SRR1 senza cause, ILE->LE).
    clearExc();
    const uint32_t ileMsr = 0x0001D032u; // ILE+EE+PR+ME+...
    ctx.msr = ileMsr;
    ctx.hid2 = PPC_HID2_PSE | PPC_HID2_LSQE;
    ctx.f[4].ps[0] = 9.0f; ctx.f[4].ps[1] = 10.0f; ctx.f[4].d = 9.0;
    ctx.dsisr = 0x12345678u;
    const uint32_t mis = base + 1u;
    CHECK(DequantizeLoad(&ctx, 4, mis, false, 3, false, pc + 40u));
    CHECK(g_Memory.rfiUnwind && ctx.srr0 == pc + 40u && ctx.dar == mis);
    CHECK(ctx.srr1 == (ileMsr & 0x87C0FFFFu));
    CHECK(ctx.msr == ((ileMsr & ~0x04EF37u) | 1u));
    CHECK((ctx.msr & 0x00000001u) != 0u && (ctx.msr & 0x00010000u) != 0u);
    CHECK((ctx.msr & 0x00004000u) == 0u && (ctx.msr & 0x00008000u) == 0u && (ctx.msr & 0x00001000u) != 0u);
    CHECK(ctx.pc == 0x80000600u && ctx.dsisr == 0x12345678u);
    CHECK(ctx.f[4].ps[0] == 9.0f && ctx.f[4].ps[1] == 10.0f && ctx.f[4].d == 9.0);

    clearExc();
    ctx.hid2 = PPC_HID2_PSE | PPC_HID2_LSQE;
    g_Memory.Write32(base + 12, 0x11223344u);
    ctx.f[4].ps[0] = 7.0f; ctx.f[4].ps[1] = 8.0f;
    CHECK(QuantizeStore(&ctx, 4, base + 14, false, 3, false, pc + 44u));
    CHECK(g_Memory.rfiUnwind && ctx.srr0 == pc + 44u && ctx.dar == base + 14u &&
          ctx.srr1 == 0u && ctx.msr == 0u && ctx.pc == 0x80000600u);
    CHECK(g_Memory.Read32(base + 12) == 0x11223344u);

    // Interprete: update PSQ con eccezione non aggiorna rA ne' destinazione/memoria.
    bool returned = false, branched = false;
    ctx.Reset();
    g_Memory.rfiUnwind = false;
    ctx.gqr[0].SetRaw((4u << 16) | 4u);
    ctx.gqr[2].SetRaw(1u);
    ctx.msr = 0x00002000u;
    ctx.hid2 = 0;
    ctx.r[3] = base + 0x20u;
    ctx.f[1].ps[0] = 3.0f; ctx.f[1].ps[1] = 4.0f; ctx.f[1].d = 3.0;
    ctx.pc = pc + 48u;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xE4230004u, true)); // psq_lu
    CHECK(returned && g_Memory.rfiUnwind && !branched);
    CHECK(ctx.pc == 0x80000700u && ctx.srr0 == pc + 48u &&
          ctx.srr1 == ((0x00002000u & 0x87C0FFFFu) | 0x00080000u));
    CHECK(ctx.msr == PPC_ExceptionMsr(0x00002000u) && ctx.r[3] == base + 0x20u);
    CHECK(ctx.f[1].ps[0] == 3.0f && ctx.f[1].ps[1] == 4.0f && ctx.f[1].d == 3.0);

    ctx.Reset();
    g_Memory.rfiUnwind = false;
    ctx.gqr[2].SetRaw(1u);
    ctx.msr = 0x00002000u;
    ctx.hid2 = PPC_HID2_PSE | PPC_HID2_LSQE;
    ctx.r[3] = base + 0x30u;
    g_Memory.Write8(base + 0x34, 0x77); g_Memory.Write8(base + 0x35, 0x88);
    ctx.pc = pc + 52u;
    returned = false; branched = true;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xF4232004u, true)); // psq_stu f1,4(r3),0,2
    CHECK(returned && g_Memory.rfiUnwind && !branched);
    CHECK(ctx.pc == 0x80000700u && ctx.srr0 == pc + 52u &&
          ctx.srr1 == ((0x00002000u & 0x87C0FFFFu) | 0x00080000u));
    CHECK(ctx.msr == PPC_ExceptionMsr(0x00002000u) && ctx.r[3] == base + 0x30u);
    CHECK(g_Memory.Read8(base + 0x34) == 0x77 && g_Memory.Read8(base + 0x35) == 0x88);

    // Interprete: update riuscito (diretto e indicizzato) aggiorna rA.
    ctx.Reset();
    g_Memory.rfiUnwind = false;
    ctx.gqr[0].SetRaw((4u << 16) | 4u);
    ctx.msr = 0x00002000u;
    ctx.hid2 = PPC_HID2_PSE | PPC_HID2_LSQE;
    ctx.r[3] = base + 0x40u;
    g_Memory.Write8(base + 0x44, 5); g_Memory.Write8(base + 0x45, 6);
    ctx.pc = pc + 56u;
    returned = false; branched = true;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xE4230004u, true)); // psq_lu
    CHECK(!returned && !g_Memory.rfiUnwind && !branched && ctx.pc == pc + 60u);
    CHECK(ctx.r[3] == base + 0x44u && ctx.f[1].ps[0] == 5.0f &&
          ctx.f[1].ps[1] == 6.0f && ctx.f[1].d == 5.0);

    ctx.Reset();
    g_Memory.rfiUnwind = false;
    ctx.gqr[0].SetRaw((4u << 16) | 4u);
    ctx.msr = 0x00002000u;
    ctx.hid2 = PPC_HID2_PSE;
    ctx.r[3] = base + 0x50u;
    ctx.r[4] = 0x08u;
    g_Memory.Write8(base + 0x58, 7); g_Memory.Write8(base + 0x59, 8);
    ctx.pc = pc + 64u;
    returned = false; branched = true;
    CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x1023204Cu, true)); // psq_lux
    CHECK(!returned && !g_Memory.rfiUnwind && !branched && ctx.pc == pc + 68u);
    CHECK(ctx.r[3] == base + 0x58u && ctx.f[1].ps[0] == 7.0f &&
          ctx.f[1].ps[1] == 8.0f && ctx.f[1].d == 7.0);

    // Interprete: dcbz_l con rD!=0 o Rc=1 -> ILLEGAL, senza toccare cache/blocco.
    const uint32_t blk = 0x80214000u;
    const uint32_t slot = (blk >> 5) & 511u;
    const uint32_t badDcbz[] = {0x10202FECu, 0x10002FEDu};
    for (uint32_t w : badDcbz) {
        ctx.Reset();
        g_Memory.rfiUnwind = false;
        ctx.msr = 0x00009032u;
        ctx.hid2 = PPC_HID2_LCE | PPC_HID2_DCHEE;
        ctx.r[5] = blk;
        ctx.lockedCacheValid[slot] = false;
        ctx.lockedCacheTag[slot] = 0;
        fillBlock(blk, 0xAAu);
        const uint32_t at = pc + 72u;
        ctx.pc = at;
        returned = false; branched = true;
        CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, w, true));
        CHECK(returned && g_Memory.rfiUnwind && !branched);
        CHECK(ctx.srr0 == at && ctx.srr1 == ((0x00009032u & 0x87C0FFFFu) | 0x00080000u));
        CHECK(ctx.msr == PPC_ExceptionMsr(0x00009032u) && ctx.pc == 0x80000700u);
        CHECK(ctx.hid2 == (PPC_HID2_LCE | PPC_HID2_DCHEE));
        CHECK(!ctx.lockedCacheValid[slot] && ctx.lockedCacheTag[slot] == 0u);
        CHECK(blockIs(blk, 0xAAu));
    }

    // Interprete: dcbi con rD!=0 o Rc=1 -> ILLEGAL (in supervisor, dove la dcbi valida e' nop).
    const uint32_t badDcbi[] = {0x7C2003ACu, 0x7C0003ADu};
    for (uint32_t w : badDcbi) {
        ctx.Reset();
        g_Memory.rfiUnwind = false;
        ctx.msr = 0;
        const uint32_t at = pc + 76u;
        ctx.pc = at;
        returned = false; branched = true;
        CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, w, true));
        CHECK(returned && g_Memory.rfiUnwind && !branched);
        CHECK(ctx.srr0 == at && ctx.srr1 == 0x00080000u && ctx.msr == 0u && ctx.pc == 0x80000700u);
    }

    g_GameContext = savedCtx;
    g_Memory.rfiUnwind = savedRfi;
}

static void TestFpuFpscr() {
    PPCContext ctx{};
    ctx.Reset();
    const uint64_t kPosInf = 0x7FF0000000000000ull;
    const uint64_t kQNaN = 0x7FF8000000000000ull;
    const uint64_t kSNaN = 0x7FF0000000000001ull;
    auto FromBits = [](uint64_t b) -> double { return std::bit_cast<double>(b); };

    // FPRF classify
    {
        ctx.fpscr = 0;
        auto FprfIs = [&](double v, uint32_t expect) {
            PPC_FpSetFprf(&ctx, PPC_FpClassifyF64(v));
            return ((ctx.fpscr >> 12) & 0x1Fu) == expect;
        };
        CHECK(FprfIs(1.0, 0x04u));
        CHECK(FprfIs(-1.0, 0x08u));
        CHECK(FprfIs(FromBits(kPosInf), 0x05u));
        CHECK(FprfIs(FromBits(kPosInf | (1ull << 63)), 0x09u));
        CHECK(FprfIs(0.0, 0x02u));
        CHECK(FprfIs(FromBits(1ull << 63), 0x12u));
        CHECK(FprfIs(FromBits(1ull), 0x14u));
        CHECK(FprfIs(FromBits(1ull | (1ull << 63)), 0x18u));
        CHECK(FprfIs(FromBits(kQNaN), 0x11u));
        PPC_FpSetFprf(&ctx, PPC_FpClassifyF32(std::numeric_limits<float>::infinity()));
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x05u);
        PPC_FpSetFprf(&ctx, PPC_FpClassifyF32(-0.0f));
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x12u);
        PPC_FpSetFprf(&ctx, PPC_FpClassifyF32(std::numeric_limits<float>::denorm_min()));
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x14u);
        PPC_FpSetFprf(&ctx, PPC_FpClassifyF32(std::numeric_limits<float>::quiet_NaN()));
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x11u);
    }
    // FX/VX/FEX recompute, mtfsb0/1, mtfsf/mtfsfi/mcrfs
    {
        ctx.fpscr = FPSCR_XX;
        PPC_FpFpscrUpdated(&ctx);
        CHECK((ctx.fpscr & (FPSCR_FX | FPSCR_FEX)) == 0u);
        ctx.fpscr = FPSCR_XX | FPSCR_XE;
        PPC_FpFpscrUpdated(&ctx);
        CHECK((ctx.fpscr & FPSCR_FEX) != 0u);
        ctx.fpscr = FPSCR_VXVC;
        PPC_FpFpscrUpdated(&ctx);
        CHECK((ctx.fpscr & FPSCR_VX) != 0u && (ctx.fpscr & FPSCR_FEX) == 0u);
        ctx.fpscr = 0;
        PPC_FpSetException(&ctx, FPSCR_ZX);
        CHECK((ctx.fpscr & (FPSCR_ZX | FPSCR_FX)) == (FPSCR_ZX | FPSCR_FX));
        CHECK((ctx.fpscr & FPSCR_FEX) == 0u);
        ctx.fpscr |= FPSCR_ZE;
        PPC_FpFpscrUpdated(&ctx);
        CHECK((ctx.fpscr & FPSCR_FEX) != 0u);
        PPC_FpMtfsb0(&ctx, 5); // ZX
        CHECK((ctx.fpscr & FPSCR_ZX) == 0u && (ctx.fpscr & FPSCR_FEX) == 0u && (ctx.fpscr & FPSCR_FX) != 0u);
        ctx.fpscr = 0;
        PPC_FpMtfsb1(&ctx, 3); // OX
        CHECK(ctx.fpscr == FPSCR_OX);
        ctx.fpscr = 0;
        PPC_FpMtfsb1(&ctx, 7); // VXSNAN
        CHECK((ctx.fpscr & (FPSCR_VXSNAN | FPSCR_FX | FPSCR_VX)) == (FPSCR_VXSNAN | FPSCR_FX | FPSCR_VX));
        PPC_FpMtfsb0(&ctx, 7);
        CHECK((ctx.fpscr & (FPSCR_VXSNAN | FPSCR_VX)) == 0u);
        ctx.fpscr = 0;
        PPC_FpMtfsfi(&ctx, 7, 0x1); // RN = toward zero
        CHECK((ctx.fpscr & 3u) == 1u);
        PPC_FpMtfsfi(&ctx, 0, 0x4); // FEX ricalcolato a 0
        CHECK((ctx.fpscr & FPSCR_FEX) == 0u);
        ctx.fpscr = 0;
        PPC_FpMtfsf(&ctx, 0x80u, 0xF0000000u); // fm bit7 -> nibble alto
        CHECK((ctx.fpscr & 0xF0000000u) == (FPSCR_FX | FPSCR_OX));
        ctx.fpscr = 0;
        PPC_FpMtfsf(&ctx, 0x01u, 0x00000001u); // fm bit0 -> RN
        CHECK((ctx.fpscr & 3u) == 1u);
        ctx.fpscr = 0xFFFFFFFFu;
        PPC_FpMcrfs(&ctx, 0, 1);
        CHECK(ctx.GetCRField(0) == 0xFu && (ctx.fpscr & 0x03000000u) == 0u && (ctx.fpscr & FPSCR_VX) != 0u);
        ctx.fpscr = 0xFFFFFFFFu;
        PPC_FpMcrfs(&ctx, 1, 0);
        CHECK(ctx.GetCRField(1) == 0xFu && (ctx.fpscr & FPSCR_FX) == 0u && (ctx.fpscr & FPSCR_FEX) != 0u);
    }
    // fcmpu/fcmpo: CR, FPCC, VXSNAN/VXVC, VE
    {
        ctx.fpscr = 0; ctx.cr = 0;
        PPC_FpCompare(&ctx, 0, 1.0, 2.0, false);
        CHECK(ctx.GetCRField(0) == 8u && ((ctx.fpscr >> 12) & 0xFu) == 8u && (ctx.fpscr & (FPSCR_FX | FPSCR_VX)) == 0u);
        PPC_FpCompare(&ctx, 2, 1.0, 1.0, true);
        CHECK(ctx.GetCRField(2) == 2u && ((ctx.fpscr >> 12) & 0xFu) == 2u);
        PPC_FpCompare(&ctx, 3, 3.0, 1.0, false);
        CHECK(ctx.GetCRField(3) == 4u && ((ctx.fpscr >> 12) & 0xFu) == 4u);
        ctx.fpscr = 0;
        PPC_FpCompare(&ctx, 0, FromBits(kQNaN), 1.0, false);
        CHECK(ctx.GetCRField(0) == 1u && (ctx.fpscr & (FPSCR_VXVC | FPSCR_FX)) == 0u);
        ctx.fpscr = 0;
        PPC_FpCompare(&ctx, 0, FromBits(kQNaN), 1.0, true);
        CHECK(ctx.GetCRField(0) == 1u && (ctx.fpscr & (FPSCR_VXVC | FPSCR_FX | FPSCR_VX)) == (FPSCR_VXVC | FPSCR_FX | FPSCR_VX));
        ctx.fpscr = 0;
        PPC_FpCompare(&ctx, 0, FromBits(kSNaN), 1.0, true);
        CHECK((ctx.fpscr & (FPSCR_VXSNAN | FPSCR_VXVC | FPSCR_FX)) == (FPSCR_VXSNAN | FPSCR_VXVC | FPSCR_FX));
        ctx.fpscr = FPSCR_VE;
        PPC_FpCompare(&ctx, 0, FromBits(kSNaN), 1.0, true);
        CHECK((ctx.fpscr & FPSCR_VXSNAN) != 0u && (ctx.fpscr & FPSCR_VXVC) == 0u);
    }
    // fctiw/fctiwz: arrotondamento, saturazione, VXCVI/XX/FI/FR, VE, -0
    {
        ctx.fpscr = 0;
        PPC_FpFctiw(&ctx, 1, 2.5, false);
        CHECK(ctx.f[1].u64 == (0xFFF8000000000000ull | 2ull));
        CHECK((ctx.fpscr & (FPSCR_FX | FPSCR_XX | FPSCR_FI | FPSCR_FR)) == (FPSCR_FX | FPSCR_XX | FPSCR_FI));
        ctx.fpscr = 0;
        PPC_FpFctiw(&ctx, 1, 3.5, false);
        CHECK(ctx.f[1].u64 == (0xFFF8000000000000ull | 4ull));
        PPC_FpFctiw(&ctx, 1, -2.9, true);
        CHECK(ctx.f[1].u64 == (0xFFF8000000000000ull | (uint32_t)(int32_t)-2));
        ctx.fpscr = 0;
        PPC_FpFctiw(&ctx, 1, -0.5, true);
        CHECK(ctx.f[1].u64 == 0xFFF8000100000000ull);
        CHECK((ctx.fpscr & (FPSCR_XX | FPSCR_FI | FPSCR_FR)) == (FPSCR_XX | FPSCR_FI));
        ctx.fpscr = 0;
        PPC_FpFctiw(&ctx, 1, 1e10, false);
        CHECK(ctx.f[1].u64 == 0xFFF800007FFFFFFFull);
        CHECK((ctx.fpscr & (FPSCR_VXCVI | FPSCR_FX | FPSCR_FI | FPSCR_FR)) == (FPSCR_VXCVI | FPSCR_FX));
        ctx.fpscr = 0;
        PPC_FpFctiw(&ctx, 1, FromBits(kQNaN), false);
        CHECK(ctx.f[1].u64 == 0xFFF8000080000000ull && (ctx.fpscr & FPSCR_VXCVI) != 0u && (ctx.fpscr & FPSCR_VXSNAN) == 0u);
        ctx.fpscr = 0;
        PPC_FpFctiw(&ctx, 1, FromBits(kSNaN), false);
        CHECK((ctx.fpscr & (FPSCR_VXCVI | FPSCR_VXSNAN)) == (FPSCR_VXCVI | FPSCR_VXSNAN));
        ctx.f[1].u64 = 0x123456789ABCDEF0ull;
        ctx.fpscr = FPSCR_VE;
        PPC_FpFctiw(&ctx, 1, FromBits(kQNaN), false);
        CHECK(ctx.f[1].u64 == 0x123456789ABCDEF0ull && (ctx.fpscr & FPSCR_VXCVI) != 0u);
        ctx.fpscr = 1; // RN toward zero
        PPC_FpFctiw(&ctx, 1, 2.9, false);
        CHECK(ctx.f[1].u64 == (0xFFF8000000000000ull | 2ull));
    }
    // binary single/double: XX/FI/FR/FPRF, force25 fmuls, ZX/NaN/inf, VE/ZE
    {
        ctx.fpscr = 0;
        PPC_FpBinary(&ctx, 1, 1.0, 1e-10, PPC_FP_ADD, true);
        CHECK(ctx.f[1].d == 1.0 && ctx.f[1].ps[0] == 1.0f && ctx.f[1].ps[1] == 1.0f);
        CHECK((ctx.fpscr & (FPSCR_XX | FPSCR_FI | FPSCR_FR | FPSCR_FX)) == (FPSCR_XX | FPSCR_FI | FPSCR_FX));
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x04u);
        ctx.fpscr = 0;
        PPC_FpBinary(&ctx, 1, 1.0, 1e-7, PPC_FP_ADD, true);
        CHECK((ctx.fpscr & (FPSCR_XX | FPSCR_FI | FPSCR_FR)) == (FPSCR_XX | FPSCR_FI | FPSCR_FR));
        CHECK(ctx.f[1].d == (double)(float)(1.0 + 1e-7));
        ctx.fpscr = 0;
        PPC_FpBinary(&ctx, 1, 1.0, 2.0, PPC_FP_ADD, true);
        CHECK(ctx.f[1].d == 3.0 && (ctx.fpscr & (FPSCR_XX | FPSCR_FI | FPSCR_FR | FPSCR_FX)) == 0u);
        CHECK(PPC_FpForce25Bit(1.0 + std::ldexp(1.0, -25)) == 1.0 + std::ldexp(1.0, -24));
        CHECK(PPC_FpForce25Bit(1.0 + std::ldexp(1.0, -26)) == 1.0);
        CHECK(PPC_FpForce25Bit(1.5) == 1.5);
        // fmuls: il moltiplicatore passa per force25 (1+2^-25+2^-26 -> 1+2^-24)
        ctx.fpscr = 0;
        PPC_FpBinary(&ctx, 1, 1.5, 1.0 + std::ldexp(1.0, -25) + std::ldexp(1.0, -26), PPC_FP_MUL, true);
        CHECK(ctx.f[1].d == 1.5 + std::ldexp(1.0, -23));
        // double: FI/FR restano su add esatto, fmul li azzera
        ctx.fpscr = FPSCR_FI | FPSCR_FR;
        PPC_FpBinary(&ctx, 1, 2.0, 3.0, PPC_FP_ADD, false);
        CHECK(ctx.f[1].d == 5.0 && (ctx.fpscr & (FPSCR_FI | FPSCR_FR | FPSCR_XX | FPSCR_FX)) == (FPSCR_FI | FPSCR_FR));
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x04u);
        ctx.fpscr = FPSCR_FI | FPSCR_FR;
        PPC_FpBinary(&ctx, 1, 2.0, 3.0, PPC_FP_MUL, false);
        CHECK(ctx.f[1].d == 6.0 && (ctx.fpscr & (FPSCR_FI | FPSCR_FR)) == 0u);
        ctx.fpscr = 0;
        PPC_FpBinary(&ctx, 1, FromBits(kPosInf), 0.0, PPC_FP_MUL, false);
        CHECK(std::isnan(ctx.f[1].d));
        CHECK((ctx.fpscr & (FPSCR_VXIMZ | FPSCR_VX | FPSCR_FX)) == (FPSCR_VXIMZ | FPSCR_VX | FPSCR_FX));
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x11u);
        ctx.fpscr = 0;
        PPC_FpBinary(&ctx, 1, 0.0, 0.0, PPC_FP_DIV, false);
        CHECK(std::isnan(ctx.f[1].d) && (ctx.fpscr & FPSCR_VXZDZ) != 0u);
        ctx.fpscr = 0;
        PPC_FpBinary(&ctx, 1, 1.0, 0.0, PPC_FP_DIV, false);
        CHECK(std::isinf(ctx.f[1].d) && ctx.f[1].d > 0.0 && (ctx.fpscr & (FPSCR_ZX | FPSCR_FX)) == (FPSCR_ZX | FPSCR_FX));
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x05u);
        ctx.fpscr = 0;
        PPC_FpBinary(&ctx, 1, FromBits(kPosInf), FromBits(kPosInf | (1ull << 63)), PPC_FP_ADD, false);
        CHECK(std::isnan(ctx.f[1].d) && (ctx.fpscr & FPSCR_VXISI) != 0u);
        ctx.fpscr = 0;
        PPC_FpBinary(&ctx, 1, FromBits(kSNaN), 1.0, PPC_FP_ADD, false);
        CHECK(ctx.f[1].u64 == (kSNaN | 0x0008000000000000ull));
        CHECK((ctx.fpscr & (FPSCR_VXSNAN | FPSCR_VX | FPSCR_FX)) == (FPSCR_VXSNAN | FPSCR_VX | FPSCR_FX));
        ctx.f[1].u64 = 0x1111111111111111ull;
        ctx.fpscr = FPSCR_ZE;
        PPC_FpBinary(&ctx, 1, 1.0, 0.0, PPC_FP_DIV, true);
        CHECK(ctx.f[1].u64 == 0x1111111111111111ull && (ctx.fpscr & FPSCR_ZX) != 0u && (ctx.fpscr & FPSCR_FEX) != 0u);
        ctx.f[1].u64 = 0x2222222222222222ull;
        ctx.fpscr = FPSCR_VE;
        PPC_FpBinary(&ctx, 1, FromBits(kPosInf), FromBits(kPosInf | (1ull << 63)), PPC_FP_ADD, false);
        CHECK(ctx.f[1].u64 == 0x2222222222222222ull);
        CHECK((ctx.fpscr & (FPSCR_VXISI | FPSCR_VX | FPSCR_FX | FPSCR_FEX)) == (FPSCR_VXISI | FPSCR_VX | FPSCR_FX | FPSCR_FEX));
    }
    // fsqrt/fsqrts, frsp
    {
        ctx.fpscr = 0;
        PPC_FpSqrt(&ctx, 1, 4.0, false);
        CHECK(ctx.f[1].d == 2.0 && ((ctx.fpscr >> 12) & 0x1Fu) == 0x04u && (ctx.fpscr & FPSCR_FX) == 0u);
        PPC_FpSqrt(&ctx, 1, -1.0, false);
        CHECK(std::isnan(ctx.f[1].d) && (ctx.fpscr & FPSCR_VXSQRT) != 0u && (ctx.fpscr & FPSCR_VX) != 0u);
        ctx.fpscr = 0;
        PPC_FpSqrt(&ctx, 1, 2.0, true);
        CHECK(ctx.f[1].ps[0] == (float)std::sqrt(2.0) && ctx.f[1].ps[1] == ctx.f[1].ps[0]);
        CHECK((ctx.fpscr & (FPSCR_XX | FPSCR_FI)) == (FPSCR_XX | FPSCR_FI));
        ctx.fpscr = 0;
        PPC_FpFrsp(&ctx, 1, 1.0 + std::ldexp(1.0, -30));
        CHECK(ctx.f[1].d == 1.0 && (ctx.fpscr & (FPSCR_XX | FPSCR_FI | FPSCR_FR)) == (FPSCR_XX | FPSCR_FI));
        ctx.fpscr = 0;
        PPC_FpFrsp(&ctx, 1, FromBits(kQNaN));
        CHECK(std::isnan(ctx.f[1].d) && (ctx.fpscr & FPSCR_FX) == 0u && ((ctx.fpscr >> 12) & 0x1Fu) == 0x11u);
        ctx.f[1].u64 = 0x4444444444444444ull;
        ctx.fpscr = FPSCR_VE;
        PPC_FpFrsp(&ctx, 1, FromBits(kSNaN));
        CHECK(ctx.f[1].u64 == 0x4444444444444444ull && (ctx.fpscr & FPSCR_VXSNAN) != 0u);
    }
    // FMA (add/sub/neg, VXIMZ, SNaN, VE)
    {
        ctx.fpscr = 0;
        PPC_FpFma(&ctx, 1, 1.5, 2.0, 0.25, true, false, false);
        CHECK(ctx.f[1].d == 3.25 && ctx.f[1].ps[0] == 3.25f && ctx.f[1].ps[1] == 3.25f);
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x04u && (ctx.fpscr & FPSCR_FX) == 0u);
        PPC_FpFma(&ctx, 1, 1.5, 2.0, 0.25, true, true, false);
        CHECK(ctx.f[1].d == 2.75);
        PPC_FpFma(&ctx, 1, 1.5, 2.0, 0.25, true, false, true);
        CHECK(ctx.f[1].d == -3.25);
        PPC_FpFma(&ctx, 1, 1.5, 2.0, 0.25, true, true, true);
        CHECK(ctx.f[1].d == -2.75);
        ctx.fpscr = 0;
        PPC_FpFma(&ctx, 1, 0.0, FromBits(kPosInf), 1.0, false, false, false);
        CHECK(std::isnan(ctx.f[1].d) && (ctx.fpscr & FPSCR_VXIMZ) != 0u);
        ctx.fpscr = 0;
        PPC_FpFma(&ctx, 1, 1.0, 2.0, FromBits(kSNaN), false, false, false);
        CHECK(ctx.f[1].u64 == (kSNaN | 0x0008000000000000ull) && (ctx.fpscr & FPSCR_VXSNAN) != 0u);
        ctx.f[1].u64 = 0x5555555555555555ull;
        ctx.fpscr = FPSCR_VE;
        PPC_FpFma(&ctx, 1, 0.0, FromBits(kPosInf), 1.0, false, false, false);
        CHECK(ctx.f[1].u64 == 0x5555555555555555ull && (ctx.fpscr & FPSCR_VXIMZ) != 0u);
    }
    // fres/frsqrte
    {
        ctx.fpscr = 0;
        PPC_FpRes(&ctx, 1, 0.0);
        CHECK((ctx.fpscr & (FPSCR_ZX | FPSCR_FX | FPSCR_VX)) == (FPSCR_ZX | FPSCR_FX));
        CHECK(ctx.f[1].d == PPC_ApproxReciprocal(0.0));
        ctx.fpscr = 0;
        PPC_FpRes(&ctx, 1, 4.0);
        CHECK(ctx.f[1].d == PPC_ApproxReciprocal(4.0) && ctx.f[1].ps[1] == ctx.f[1].ps[0]);
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x04u && (ctx.fpscr & FPSCR_FX) == 0u);
        ctx.fpscr = 0;
        PPC_FpRsqrte(&ctx, 1, -1.0);
        CHECK((ctx.fpscr & (FPSCR_VXSQRT | FPSCR_VX | FPSCR_FX)) == (FPSCR_VXSQRT | FPSCR_VX | FPSCR_FX));
        ctx.fpscr = 0;
        PPC_FpRsqrte(&ctx, 1, 4.0);
        CHECK(ctx.f[1].d == PPC_ApproxRsqrt(4.0));
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == PPC_FpClassifyF64(PPC_ApproxRsqrt(4.0)));
        ctx.f[1].u64 = 0x6666666666666666ull;
        ctx.fpscr = FPSCR_VE;
        PPC_FpRsqrte(&ctx, 1, FromBits(kSNaN));
        CHECK(ctx.f[1].u64 == 0x6666666666666666ull && (ctx.fpscr & FPSCR_VXSNAN) != 0u);
    }
    // paired-single ops
    {
        ctx.fpscr = 0;
        PPC_FpPsBinary(&ctx, 1, 1.0, 2.0, 3.0, 4.0, PPC_FP_ADD);
        CHECK(ctx.f[1].ps[0] == 4.0f && ctx.f[1].ps[1] == 6.0f && ctx.f[1].d == 4.0);
        CHECK(((ctx.fpscr >> 12) & 0x1Fu) == 0x04u && (ctx.fpscr & FPSCR_FX) == 0u);
        PPC_FpPsBinary(&ctx, 1, 5.0, 4.0, 3.0, 6.0, PPC_FP_SUB);
        CHECK(ctx.f[1].ps[0] == 2.0f && ctx.f[1].ps[1] == -2.0f && ctx.f[1].d == 2.0);
        PPC_FpPsBinary(&ctx, 1, 9.0, 8.0, 2.0, 4.0, PPC_FP_DIV);
        CHECK(ctx.f[1].ps[0] == 4.5f && ctx.f[1].ps[1] == 2.0f);
        // NaN: vince a, poi b, poi qNaN canonico
        PPC_FpPsBinary(&ctx, 1, FromBits(0x7FF8000000000001ull), 1.0, 2.5, 2.0, PPC_FP_ADD);
        CHECK(std::isnan(ctx.f[1].ps[0]) && ctx.f[1].ps[1] == 3.0f);
        PPC_FpPsBinary(&ctx, 1, 1.0, 1.0, FromBits(kQNaN), 2.0, PPC_FP_ADD);
        CHECK(std::isnan(ctx.f[1].ps[0]) && ctx.f[1].ps[1] == 3.0f);
        PPC_FpPsBinary(&ctx, 1, FromBits(kPosInf), 1.0, FromBits(kPosInf | (1ull << 63)), 2.0, PPC_FP_ADD);
        CHECK(std::isnan(ctx.f[1].ps[0]) && ctx.f[1].ps[1] == 3.0f);
        PPC_FpPsMul(&ctx, 1, 1.5, 2.0, 1.0 + std::ldexp(1.0, -25) + std::ldexp(1.0, -26), 4.0);
        CHECK(ctx.f[1].ps[0] == (float)(1.5 + std::ldexp(1.0, -23)) && ctx.f[1].ps[1] == 8.0f);
        PPC_FpPsMuls(&ctx, 1, 2.0, 3.0, 5.0, 7.0, false);
        CHECK(ctx.f[1].ps[0] == 10.0f && ctx.f[1].ps[1] == 15.0f);
        PPC_FpPsMuls(&ctx, 1, 2.0, 3.0, 5.0, 7.0, true);
        CHECK(ctx.f[1].ps[0] == 14.0f && ctx.f[1].ps[1] == 21.0f);
        PPC_FpPsMadds(&ctx, 1, 2.0, 3.0, 10.0, 20.0, 0.5, 0.25, false);
        CHECK(ctx.f[1].ps[0] == 11.0f && ctx.f[1].ps[1] == 21.5f);
        PPC_FpPsMadds(&ctx, 1, 2.0, 3.0, 10.0, 20.0, 0.5, 0.25, true);
        CHECK(ctx.f[1].ps[0] == 10.5f && ctx.f[1].ps[1] == 20.75f);
        PPC_FpPsSum(&ctx, 1, 1.0, 2.0, 3.0, 4.0, 7.0, 8.0, false);
        CHECK(ctx.f[1].ps[0] == 5.0f && ctx.f[1].ps[1] == 8.0f);
        PPC_FpPsSum(&ctx, 1, 1.0, 2.0, 3.0, 4.0, 7.0, 8.0, true);
        CHECK(ctx.f[1].ps[0] == 7.0f && ctx.f[1].ps[1] == 5.0f);
        PPC_FpPsMadd(&ctx, 1, 2.0, 3.0, 10.0, 20.0, 0.5, 0.5, false, false);
        CHECK(ctx.f[1].ps[0] == 11.0f && ctx.f[1].ps[1] == 21.5f);
        PPC_FpPsMadd(&ctx, 1, 2.0, 3.0, 10.0, 20.0, 0.5, 0.5, true, false);
        CHECK(ctx.f[1].ps[0] == -9.0f && ctx.f[1].ps[1] == -18.5f);
        PPC_FpPsMadd(&ctx, 1, 2.0, 3.0, 10.0, 20.0, 0.5, 0.5, false, true);
        CHECK(ctx.f[1].ps[0] == -11.0f && ctx.f[1].ps[1] == -21.5f);
        PPC_FpPsMadd(&ctx, 1, 2.0, 3.0, 10.0, 20.0, 0.5, 0.5, true, true);
        CHECK(ctx.f[1].ps[0] == 9.0f && ctx.f[1].ps[1] == 18.5f);
        ctx.fpscr = 0;
        PPC_FpPsRes(&ctx, 1, 0.0, 4.0);
        CHECK((ctx.fpscr & (FPSCR_ZX | FPSCR_FX)) == (FPSCR_ZX | FPSCR_FX));
        CHECK(ctx.f[1].ps[0] == (float)PPC_ApproxReciprocal(0.0) && ctx.f[1].ps[1] == (float)PPC_ApproxReciprocal(4.0));
        ctx.fpscr = 0;
        PPC_FpPsRsqrte(&ctx, 1, -1.0, 4.0);
        CHECK((ctx.fpscr & (FPSCR_VXSQRT | FPSCR_VX | FPSCR_FX)) == (FPSCR_VXSQRT | FPSCR_VX | FPSCR_FX));
        CHECK(ctx.f[1].ps[1] == (float)PPC_ApproxRsqrt(4.0));
    }
    // PSQ load/store: scale, clamp, NaN/inf, denormal float, w
    {
        PPCContext q{};
        q.Reset();
        q.hid2 = PPC_HID2_PSE | PPC_HID2_LSQE;
        const uint32_t base = 0x80020000u;
        const uint32_t pc = 0x80004000u;
        q.gqr[0].SetRaw(((uint32_t)0x3Fu << 24) | (4u << 16)); // l_scale=-1, l_type=u8
        CHECK(DecodeGqrScale(q.gqr[0].l_scale) == -1);
        g_Memory.Write8(base, 3);
        g_Memory.Write8(base + 1, 2);
        CHECK(!DequantizeLoad(&q, 1, base, false, 0, false, pc));
        CHECK(q.f[1].ps[0] == 6.0f && q.f[1].ps[1] == 4.0f && q.f[1].d == 6.0);
        q.gqr[1].SetRaw(7u << 16); // l_type=s16
        g_Memory.Write16(base + 8, (uint16_t)(int16_t)-1234);
        CHECK(!DequantizeLoad(&q, 2, base + 8, true, 1, false, pc));
        CHECK(q.f[2].ps[0] == -1234.0f && q.f[2].ps[1] == 1.0f);
        q.gqr[2].SetRaw(0u); // l_type=float
        g_Memory.Write32(base + 16, std::bit_cast<uint32_t>(1.5f));
        g_Memory.Write32(base + 20, std::bit_cast<uint32_t>(-2.25f));
        CHECK(!DequantizeLoad(&q, 3, base + 16, false, 2, false, pc));
        CHECK(q.f[3].ps[0] == 1.5f && q.f[3].ps[1] == -2.25f && q.f[3].d == 1.5);
        q.gqr[3].SetRaw((1u << 8) | 4u); // s_scale=1, s_type=u8
        CHECK(DecodeGqrScale(q.gqr[3].s_scale) == 1);
        q.f[4].ps[0] = 1.5f; q.f[4].ps[1] = 300.0f;
        CHECK(!QuantizeStore(&q, 4, base + 32, false, 3, false, pc));
        CHECK(g_Memory.Read8(base + 32) == 3 && g_Memory.Read8(base + 33) == 255);
        q.f[4].ps[0] = -0.4f; q.f[4].ps[1] = std::numeric_limits<float>::quiet_NaN();
        CHECK(!QuantizeStore(&q, 4, base + 34, false, 3, false, pc));
        CHECK(g_Memory.Read8(base + 34) == 0 && g_Memory.Read8(base + 35) == 255);
        q.gqr[4].SetRaw(7u); // s_type=s16
        q.f[5].ps[0] = 1000.9f; q.f[5].ps[1] = -40000.0f;
        CHECK(!QuantizeStore(&q, 5, base + 40, false, 4, false, pc));
        CHECK(g_Memory.Read16(base + 40) == 1000 && (int16_t)g_Memory.Read16(base + 42) == -32768);
        q.gqr[5].SetRaw(0u); // s_type=float
        q.f[6].ps[0] = std::ldexp(1.0f, -140); q.f[6].ps[1] = 1.5f;
        CHECK(!QuantizeStore(&q, 6, base + 48, false, 5, false, pc));
        CHECK(g_Memory.Read32(base + 48) == 0u && g_Memory.Read32(base + 52) == std::bit_cast<uint32_t>(1.5f));
        g_Memory.Write32(base + 56, 0xDEADBEEFu); g_Memory.Write32(base + 60, 0xCAFEBABEu);
        q.f[6].ps[0] = 2.5f;
        CHECK(!QuantizeStore(&q, 6, base + 56, true, 5, false, pc));
        CHECK(g_Memory.Read32(base + 56) == std::bit_cast<uint32_t>(2.5f) && g_Memory.Read32(base + 60) == 0xCAFEBABEu);
    }
}

constexpr uint32_t kFpParityPc = 0x80227000u;

static bool FpRegEqual(const PairedSingle& a, const PairedSingle& b) {
    return a.u64 == b.u64 &&
           std::bit_cast<uint32_t>(a.ps[0]) == std::bit_cast<uint32_t>(b.ps[0]) &&
           std::bit_cast<uint32_t>(a.ps[1]) == std::bit_cast<uint32_t>(b.ps[1]);
}

static bool FpStatesEqual(const PPCContext& a, const PPCContext& b) {
    if (a.pc != b.pc || a.fpscr != b.fpscr || a.cr != b.cr) return false;
    for (int i = 0; i < 32; ++i) {
        if (a.r[i] != b.r[i] || !FpRegEqual(a.f[i], b.f[i])) return false;
    }
    return true;
}

static void InitFpParityContext(PPCContext& c, uint32_t pc, uint32_t fpscr) {
    c.Reset();
    c.msr = 0x00002000u; // MSR[FP]
    c.hid2 = PPC_HID2_PSE | PPC_HID2_LSQE;
    c.gqr[0].SetRaw((4u << 16) | 4u); // l_type/s_type = u8
    c.pc = pc;
    c.fpscr = fpscr;
    c.cr = 0x2468ACE0u;
    auto Set = [&](uint32_t r, float p0, float p1) {
        c.f[r].ps[0] = p0;
        c.f[r].ps[1] = p1;
        c.f[r].d = (double)p0;
    };
    Set(1, 1.25f, -2.5f);
    Set(2, 1.5f, -2.0f);
    Set(3, 0.25f, 4.0f);
    Set(4, 3.0f, -0.5f);
    Set(5, 7.5f, 0.125f);
    Set(6, -1.0f, 0.5f);
    Set(7, 2.0f, -3.0f);
    Set(8, 0.0f, 16.0f);
}

// Oracolo: applica gli stessi helper PPC_Fp* che il lifter emette per l'istruzione.
static void ExpectedFpInstruction(PPCContext& c, uint32_t instr) {
    const uint32_t op = (instr >> 26) & 0x3Fu;
    const uint32_t xo10 = (instr >> 1) & 0x3FFu;
    const uint32_t xo5 = xo10 & 0x1Fu;
    const uint32_t fD = (instr >> 21) & 0x1Fu;
    const uint32_t fA = (instr >> 16) & 0x1Fu;
    const uint32_t fB = (instr >> 11) & 0x1Fu;
    const uint32_t fC = (instr >> 6) & 0x1Fu;
    const bool rc = (instr & 1u) != 0;
    if (op == 4) {
        if (xo10 == 0 || xo10 == 32) {
            PPC_FpCompare(&c, (instr >> 23) & 7u, (double)c.f[fA].ps[0], (double)c.f[fB].ps[0], xo10 == 32);
        } else if (xo10 == 64 || xo10 == 96) {
            PPC_FpCompare(&c, (instr >> 23) & 7u, (double)c.f[fA].ps[1], (double)c.f[fB].ps[1], xo10 == 96);
        } else if (xo10 == 72) {
            c.f[fD] = c.f[fB];
        } else if (xo10 == 40) {
            c.f[fD].ps[0] = -c.f[fB].ps[0];
            c.f[fD].ps[1] = -c.f[fB].ps[1];
            c.f[fD].d = (double)c.f[fD].ps[0];
        } else if (xo10 == 264) {
            c.f[fD].ps[0] = std::abs(c.f[fB].ps[0]);
            c.f[fD].ps[1] = std::abs(c.f[fB].ps[1]);
            c.f[fD].d = (double)c.f[fD].ps[0];
        } else if (xo10 == 136) {
            c.f[fD].ps[0] = -std::abs(c.f[fB].ps[0]);
            c.f[fD].ps[1] = -std::abs(c.f[fB].ps[1]);
            c.f[fD].d = (double)c.f[fD].ps[0];
        } else if (xo10 == 528 || xo10 == 560 || xo10 == 592 || xo10 == 624) {
            const bool hiFirst = (xo10 == 592 || xo10 == 624);
            const bool hiSecond = (xo10 == 560 || xo10 == 624);
            const float p0 = hiFirst ? c.f[fA].ps[1] : c.f[fA].ps[0];
            const float p1 = hiSecond ? c.f[fB].ps[1] : c.f[fB].ps[0];
            c.f[fD].ps[0] = p0;
            c.f[fD].ps[1] = p1;
            c.f[fD].d = (double)p0;
        } else {
            switch (xo5) {
                case 10: PPC_FpPsSum(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], c.f[fC].ps[0], c.f[fC].ps[1], false); break;
                case 11: PPC_FpPsSum(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], c.f[fC].ps[0], c.f[fC].ps[1], true); break;
                case 12: PPC_FpPsMuls(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fC].ps[0], c.f[fC].ps[1], false); break;
                case 13: PPC_FpPsMuls(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fC].ps[0], c.f[fC].ps[1], true); break;
                case 14: PPC_FpPsMadds(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], c.f[fC].ps[0], c.f[fC].ps[1], false); break;
                case 15: PPC_FpPsMadds(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], c.f[fC].ps[0], c.f[fC].ps[1], true); break;
                case 18: PPC_FpPsBinary(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], PPC_FP_DIV); break;
                case 20: PPC_FpPsBinary(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], PPC_FP_SUB); break;
                case 21: PPC_FpPsBinary(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], PPC_FP_ADD); break;
                case 23: {
                    const float p0 = (c.f[fA].ps[0] >= 0.0f || std::isnan(c.f[fA].ps[0])) ? c.f[fC].ps[0] : c.f[fB].ps[0];
                    const float p1 = (c.f[fA].ps[1] >= 0.0f || std::isnan(c.f[fA].ps[1])) ? c.f[fC].ps[1] : c.f[fB].ps[1];
                    c.f[fD].ps[0] = p0;
                    c.f[fD].ps[1] = p1;
                    c.f[fD].d = (double)p0;
                    break;
                }
                case 24: PPC_FpPsRes(&c, fD, c.f[fB].ps[0], c.f[fB].ps[1]); break;
                case 25: PPC_FpPsMul(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fC].ps[0], c.f[fC].ps[1]); break;
                case 26: PPC_FpPsRsqrte(&c, fD, c.f[fB].ps[0], c.f[fB].ps[1]); break;
                case 28: PPC_FpPsMadd(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], c.f[fC].ps[0], c.f[fC].ps[1], true, false); break;
                case 29: PPC_FpPsMadd(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], c.f[fC].ps[0], c.f[fC].ps[1], false, false); break;
                case 30: PPC_FpPsMadd(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], c.f[fC].ps[0], c.f[fC].ps[1], true, true); break;
                case 31: PPC_FpPsMadd(&c, fD, c.f[fA].ps[0], c.f[fA].ps[1], c.f[fB].ps[0], c.f[fB].ps[1], c.f[fC].ps[0], c.f[fC].ps[1], false, true); break;
                default: break;
            }
        }
        if (rc) UpdateCR1(&c);
        return;
    }
    if (op == 59) {
        switch (xo5) {
            case 18: PPC_FpBinary(&c, fD, c.f[fA].d, c.f[fB].d, PPC_FP_DIV, true); break;
            case 20: PPC_FpBinary(&c, fD, c.f[fA].d, c.f[fB].d, PPC_FP_SUB, true); break;
            case 21: PPC_FpBinary(&c, fD, c.f[fA].d, c.f[fB].d, PPC_FP_ADD, true); break;
            case 22: PPC_FpSqrt(&c, fD, c.f[fB].d, true); break;
            case 24: PPC_FpRes(&c, fD, c.f[fB].d); break;
            case 25: PPC_FpBinary(&c, fD, c.f[fA].d, PPC_FpForce25Bit(c.f[fC].d), PPC_FP_MUL, true); break;
            case 28: PPC_FpFma(&c, fD, c.f[fA].d, c.f[fC].d, c.f[fB].d, true, true, false); break;
            case 29: PPC_FpFma(&c, fD, c.f[fA].d, c.f[fC].d, c.f[fB].d, true, false, false); break;
            case 30: PPC_FpFma(&c, fD, c.f[fA].d, c.f[fC].d, c.f[fB].d, true, true, true); break;
            case 31: PPC_FpFma(&c, fD, c.f[fA].d, c.f[fC].d, c.f[fB].d, true, false, true); break;
            default: break;
        }
        if (rc) UpdateCR1(&c);
        return;
    }
    if (op == 63) {
        if (xo10 == 0 || xo10 == 32) {
            PPC_FpCompare(&c, (instr >> 23) & 7u, c.f[fA].d, c.f[fB].d, xo10 == 32);
        } else if (xo10 == 64) {
            PPC_FpMcrfs(&c, (instr >> 23) & 7u, (instr >> 18) & 7u);
        } else if (xo10 == 134) {
            PPC_FpMtfsfi(&c, (instr >> 23) & 7u, (instr >> 12) & 0xFu);
        } else if (xo10 == 72) {
            c.f[fD] = c.f[fB];
        } else if (xo10 == 264) {
            c.f[fD].d = std::abs(c.f[fB].d);
            c.f[fD].ps[0] = (float)c.f[fD].d;
        } else if (xo10 == 40) {
            c.f[fD].d = -c.f[fB].d;
            c.f[fD].ps[0] = (float)c.f[fD].d;
        } else if (xo10 == 136) {
            c.f[fD].d = -std::abs(c.f[fB].d);
            c.f[fD].ps[0] = (float)c.f[fD].d;
        } else if (xo10 == 12) {
            PPC_FpFrsp(&c, fD, c.f[fB].d);
        } else if (xo10 == 14 || xo10 == 15) {
            PPC_FpFctiw(&c, fD, c.f[fB].d, xo10 == 15);
        } else if (xo10 == 583) {
            c.f[fD].u64 = 0xFFF8000000000000ull | c.fpscr;
            c.f[fD].ps[0] = (float)c.f[fD].d;
            c.f[fD].ps[1] = c.f[fD].ps[0];
        } else if (xo10 == 711) {
            PPC_FpMtfsf(&c, (instr >> 17) & 0xFFu, (uint32_t)c.f[fB].u64);
        } else if (xo10 == 38) {
            PPC_FpMtfsb1(&c, (instr >> 21) & 0x1Fu);
        } else if (xo10 == 70) {
            PPC_FpMtfsb0(&c, (instr >> 21) & 0x1Fu);
        } else {
            switch (xo5) {
                case 18: PPC_FpBinary(&c, fD, c.f[fA].d, c.f[fB].d, PPC_FP_DIV, false); break;
                case 20: PPC_FpBinary(&c, fD, c.f[fA].d, c.f[fB].d, PPC_FP_SUB, false); break;
                case 21: PPC_FpBinary(&c, fD, c.f[fA].d, c.f[fB].d, PPC_FP_ADD, false); break;
                case 22: PPC_FpSqrt(&c, fD, c.f[fB].d, false); break;
                case 23:
                    c.f[fD].d = (c.f[fA].d >= 0.0 || std::isnan(c.f[fA].d)) ? c.f[fC].d : c.f[fB].d;
                    c.f[fD].ps[0] = (float)c.f[fD].d;
                    break;
                case 24: PPC_FpRes(&c, fD, c.f[fB].d); break;
                case 25: PPC_FpBinary(&c, fD, c.f[fA].d, c.f[fC].d, PPC_FP_MUL, false); break;
                case 26: PPC_FpRsqrte(&c, fD, c.f[fB].d); break;
                case 28: PPC_FpFma(&c, fD, c.f[fA].d, c.f[fC].d, c.f[fB].d, false, true, false); break;
                case 29: PPC_FpFma(&c, fD, c.f[fA].d, c.f[fC].d, c.f[fB].d, false, false, false); break;
                case 30: PPC_FpFma(&c, fD, c.f[fA].d, c.f[fC].d, c.f[fB].d, false, true, true); break;
                case 31: PPC_FpFma(&c, fD, c.f[fA].d, c.f[fC].d, c.f[fB].d, false, false, true); break;
                default: break;
            }
        }
        if (rc) UpdateCR1(&c);
    }
}

static void CheckFpParity(const char* name, uint32_t word, uint32_t fpscr = 0,
                          void (*tweak)(PPCContext&) = nullptr) {
    PPCContext init{};
    InitFpParityContext(init, kFpParityPc, fpscr);
    if (tweak) tweak(init);
    PPCContext actual = init;
    PPCContext expect = init;
    ExpectedFpInstruction(expect, word);
    expect.pc = kFpParityPc + 4u;
    g_Memory.rfiUnwind = false;
    bool returned = false;
    bool branched = true;
    CHECK(g_Memory.Step(&actual, &returned, nullptr, &branched, word, true));
    if (returned || branched || g_Memory.rfiUnwind || !FpStatesEqual(actual, expect)) {
        std::fprintf(stderr,
            "FP parity [%s] word=0x%08X returned=%d branched=%d rfi=%d pc=%08X want=%08X fpscr=%08X want=%08X cr=%08X want=%08X\n",
            name, word, returned ? 1 : 0, branched ? 1 : 0, g_Memory.rfiUnwind ? 1 : 0,
            actual.pc, expect.pc, actual.fpscr, expect.fpscr, actual.cr, expect.cr);
        for (uint32_t i = 0; i < 32; ++i) {
            if (!FpRegEqual(actual.f[i], expect.f[i])) {
                std::fprintf(stderr, "  f%u d=%016llX ps=[%08X,%08X] want d=%016llX ps=[%08X,%08X]\n",
                    i, (unsigned long long)actual.f[i].u64,
                    std::bit_cast<uint32_t>(actual.f[i].ps[0]), std::bit_cast<uint32_t>(actual.f[i].ps[1]),
                    (unsigned long long)expect.f[i].u64,
                    std::bit_cast<uint32_t>(expect.f[i].ps[0]), std::bit_cast<uint32_t>(expect.f[i].ps[1]));
            }
        }
        std::exit(1);
    }
}

static void TestInterpreterFpParity() {
    PPCContext savedCtx = g_GameContext;
    const bool savedRfi = g_Memory.rfiUnwind;
    PPCContext& ctx = g_GameContext;

    auto SameMutableState = [](const PPCContext& a, const PPCContext& b) {
        if (a.fpscr != b.fpscr || a.cr != b.cr || a.xer != b.xer || a.lr != b.lr || a.ctr != b.ctr) return false;
        for (int i = 0; i < 32; ++i) {
            if (a.r[i] != b.r[i] || !FpRegEqual(a.f[i], b.f[i])) return false;
        }
        return true;
    };
    auto PrepareExceptionCtx = [&](uint32_t oldMsr, uint32_t at) {
        ctx.Reset();
        ctx.msr = oldMsr;
        ctx.pc = at;
        ctx.r[3] = 0x11111111u; ctx.r[4] = 0x22222222u; ctx.r[5] = 0x33333333u;
        ctx.f[1].ps[0] = 5.0f; ctx.f[1].ps[1] = -6.0f; ctx.f[1].d = 5.0;
        ctx.f[2].ps[0] = 7.5f; ctx.f[2].ps[1] = 8.25f; ctx.f[2].d = 7.5;
        ctx.f[3].ps[0] = -9.0f; ctx.f[3].ps[1] = 10.0f; ctx.f[3].d = -9.0;
        ctx.f[4].ps[0] = 11.0f; ctx.f[4].ps[1] = 12.0f; ctx.f[4].d = 11.0;
        ctx.fpscr = 0x60001F00u;
        ctx.cr = 0x13579BDFu;
        ctx.xer = 0xCAFE0000u;
        ctx.lr = 0x12345678u;
        ctx.ctr = 0x9ABCDEF0u;
        g_Memory.rfiUnwind = false;
    };

    // 1. Validazione encoding prima del gate FP-unavailable.
    {
        struct Case { uint32_t word; uint32_t oldMsr; uint32_t cause; uint32_t vector; const char* name; };
        static constexpr Case cases[] = {
            {0x1022192Au, 0x00044030u, 0x00080000u, 0x80000700u, "ps_add invalido, FP=0"},
            {0x1022192Au, 0x00002000u, 0x00080000u, 0x80000700u, "ps_add invalido, FP=1"},
            {0x1022192Au, 0x00014040u, 0x00080000u, 0xFFF00700u, "ps_add invalido, IP+ILE"},
            {0x00000001u, 0x00000000u, 0x00080000u, 0x80000700u, "op0 non-zero"},
            {0x7C000006u, 0x00000000u, 0x00080000u, 0x80000700u, "op31 invalido"},
        };
        uint32_t at = kFpParityPc;
        for (const Case& c : cases) {
            PrepareExceptionCtx(c.oldMsr, at);
            PPCContext before = ctx;
            bool returned = false, branched = true;
            CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, c.word, true));
            CHECK(returned && !branched && g_Memory.rfiUnwind);
            CHECK(ctx.pc == c.vector);
            CHECK(ctx.srr0 == at);
            CHECK(ctx.srr1 == ((c.oldMsr & 0x87C0FFFFu) | c.cause));
            CHECK(ctx.msr == PPC_ExceptionMsr(c.oldMsr));
            CHECK(SameMutableState(before, ctx));
            if (c.oldMsr & 0x00010000u) {
                CHECK((ctx.msr & 0x00010001u) == 0x00010001u);
            }
            at += 4u;
        }
    }

    // 2. Istruzione FP valida con MSR[FP]=0: FP-unavailable (nessuna causa in SRR1).
    {
        struct Case { uint32_t word; uint32_t oldMsr; uint32_t vector; const char* name; };
        static constexpr Case cases[] = {
            {0x1022182Au, 0x00000000u, 0x80000800u, "ps_add FP off"},
            {0xEC22182Au, 0x00000000u, 0x80000800u, "fadds FP off"},
            {0xFC22182Au, 0x00000000u, 0x80000800u, "fadd FP off"},
            {0x1022182Au, 0x00014040u, 0xFFF00800u, "ps_add FP off IP+ILE"},
        };
        uint32_t at = kFpParityPc + 0x40u;
        for (const Case& c : cases) {
            PrepareExceptionCtx(c.oldMsr, at);
            PPCContext before = ctx;
            bool returned = false, branched = true;
            CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, c.word, true));
            CHECK(returned && !branched && g_Memory.rfiUnwind);
            CHECK(ctx.pc == c.vector);
            CHECK(ctx.srr0 == at);
            CHECK(ctx.srr1 == (c.oldMsr & 0x87C0FFFFu));
            CHECK(ctx.msr == PPC_ExceptionMsr(c.oldMsr));
            CHECK(SameMutableState(before, ctx));
            at += 4u;
        }
    }

    // 3. Parita' FP/PS: interprete (g_Memory.Step) vs helper del lifter, bit-exact.
    // op4 (paired single)
    CheckFpParity("ps_cmpu0", 0x10821800u);
    CheckFpParity("ps_cmpo0", 0x10821840u);
    CheckFpParity("ps_cmpu1", 0x10821880u);
    CheckFpParity("ps_cmpo1", 0x108218C0u);
    CheckFpParity("ps_cmpu0 qNaN", 0x10821800u, 0, [](PPCContext& c) {
        c.f[2].ps[0] = std::bit_cast<float>(0x7FC00000u);
    });
    CheckFpParity("ps_cmpo0 sNaN", 0x10821840u, 0, [](PPCContext& c) {
        c.f[2].ps[0] = std::bit_cast<float>(0x7F800001u);
    });
    CheckFpParity("ps_cmpo1 qNaN", 0x108218C0u, 0, [](PPCContext& c) {
        c.f[3].ps[1] = std::bit_cast<float>(0x7FC00000u);
    });
    CheckFpParity("ps_cmpu1 sNaN", 0x10821880u, 0, [](PPCContext& c) {
        c.f[2].ps[1] = std::bit_cast<float>(0x7F800001u);
    });
    CheckFpParity("ps_add", 0x1022182Au);
    CheckFpParity("ps_sub", 0x10221828u);
    CheckFpParity("ps_div", 0x10221824u);
    CheckFpParity("ps_madd", 0x1022193Au);
    CheckFpParity("ps_msub", 0x10221938u);
    CheckFpParity("ps_nmsub", 0x1022193Cu);
    CheckFpParity("ps_nmadd", 0x1022193Eu);
    CheckFpParity("ps_sum0", 0x10221914u);
    CheckFpParity("ps_sum1", 0x10221916u);
    CheckFpParity("ps_muls0", 0x102200D8u);
    CheckFpParity("ps_muls1", 0x102200DAu);
    CheckFpParity("ps_madds0", 0x1022191Cu);
    CheckFpParity("ps_madds1", 0x1022191Eu);
    CheckFpParity("ps_mul", 0x102200F2u);
    CheckFpParity("ps_sel", 0x1022192Eu);
    CheckFpParity("ps_sel NaN/-0", 0x1022192Eu, 0, [](PPCContext& c) {
        c.f[2].ps[0] = std::bit_cast<float>(0x7FC00000u);
        c.f[2].ps[1] = -0.0f;
    });
    CheckFpParity("ps_res", 0x10201030u);
    CheckFpParity("ps_res zero lane", 0x10201030u, 0, [](PPCContext& c) {
        c.f[2].ps[0] = 0.0f;
    });
    CheckFpParity("ps_rsqrte", 0x10201034u);
    CheckFpParity("ps_neg", 0x10201050u);
    CheckFpParity("ps_mr", 0x10201090u);
    CheckFpParity("ps_nabs", 0x10201110u);
    CheckFpParity("ps_abs", 0x10201210u);
    CheckFpParity("ps_merge00", 0x10221C20u);
    CheckFpParity("ps_merge01", 0x10221C60u);
    CheckFpParity("ps_merge10", 0x10221CA0u);
    CheckFpParity("ps_merge11", 0x10221CE0u);
    CheckFpParity("ps_add rc=1", 0x1022182Bu);

    // op59 (single)
    CheckFpParity("fdivs", 0xEC221824u);
    CheckFpParity("fsubs", 0xEC221828u);
    CheckFpParity("fadds", 0xEC22182Au);
    CheckFpParity("fsqrts", 0xEC20102Cu);
    CheckFpParity("fres", 0xEC201030u);
    CheckFpParity("fres zero", 0xEC201030u, 0, [](PPCContext& c) { c.f[2].d = 0.0; });
    CheckFpParity("fmuls", 0xEC2200F2u);
    CheckFpParity("fmsubs", 0xEC221938u);
    CheckFpParity("fmadds", 0xEC22193Au);
    CheckFpParity("fnmsubs", 0xEC22193Cu);
    CheckFpParity("fnmadds", 0xEC22193Eu);
    CheckFpParity("fadds rc=1", 0xEC22182Bu);

    // op63 (double)
    CheckFpParity("fdiv", 0xFC221824u);
    CheckFpParity("fsub", 0xFC221828u);
    CheckFpParity("fadd", 0xFC22182Au);
    CheckFpParity("fsqrt", 0xFC20102Cu);
    CheckFpParity("fsel", 0xFC22192Eu);
    CheckFpParity("fsel NaN", 0xFC22192Eu, 0, [](PPCContext& c) {
        c.f[2].d = std::numeric_limits<double>::quiet_NaN();
    });
    CheckFpParity("fsel negativo", 0xFC22192Eu, 0, [](PPCContext& c) { c.f[2].d = -1.5; });
    CheckFpParity("fre", 0xFC201030u);
    CheckFpParity("fmul", 0xFC2200F2u);
    CheckFpParity("frsqrte", 0xFC201034u);
    CheckFpParity("fmsub", 0xFC221938u);
    CheckFpParity("fmadd", 0xFC22193Au);
    CheckFpParity("fnmsub", 0xFC22193Cu);
    CheckFpParity("fnmadd", 0xFC22193Eu);
    CheckFpParity("fcmpu cr1", 0xFC821800u);
    CheckFpParity("fcmpo cr1", 0xFC821840u);
    CheckFpParity("fcmpo cr1 qNaN", 0xFC821840u, 0, [](PPCContext& c) {
        c.f[3].d = std::numeric_limits<double>::quiet_NaN();
    });
    CheckFpParity("fmr", 0xFC201090u);
    CheckFpParity("fneg", 0xFC201050u);
    CheckFpParity("fabs", 0xFC201210u);
    CheckFpParity("fnabs", 0xFC201110u);
    CheckFpParity("frsp", 0xFC201018u);
    CheckFpParity("fctiw", 0xFC20101Cu);
    CheckFpParity("fctiwz", 0xFC20101Eu);
    CheckFpParity("mffs", 0xFC20048Eu, 0x00300000u);
    CheckFpParity("mtfsf fm=0x80", 0xFD000D8Eu);
    CheckFpParity("mtfsb1 7", 0xFCE0004Cu);
    CheckFpParity("mtfsb0 3", 0xFC60008Cu, 0xFFFFFFFFu);
    CheckFpParity("mtfsfi cr0 imm=1", 0xFC00110Cu, 0x12345678u);
    CheckFpParity("mtfsfi cr7 imm=1", 0xFF80110Cu, 0xFFFFFFFFu);
    CheckFpParity("mcrfs cr1,cr2", 0xFC880080u, 0xF0123456u);
    CheckFpParity("fadd rc=1", 0xFC22182Bu);
    CheckFpParity("fmr rc=1", 0xFC201091u);

    // 4. PSQ indicizzati: stesso esito di DequantizeLoad/QuantizeStore + aggiornamento rA.
    {
        const uint32_t base = 0x80210000u;
        g_Memory.Write8(base + 0x10, 13);
        g_Memory.Write8(base + 0x11, 17);
        PPCContext init{};
        InitFpParityContext(init, kFpParityPc, 0);
        init.r[3] = base;
        init.r[4] = 0x10u;
        PPCContext actual = init, expect = init;
        g_Memory.rfiUnwind = false;
        bool returned = false, branched = true;
        CHECK(g_Memory.Step(&actual, &returned, nullptr, &branched, 0x1023200Cu, true)); // psq_lx f1,r3,r4,0,0
        CHECK(!returned && !branched && !g_Memory.rfiUnwind && actual.pc == kFpParityPc + 4u);
        const uint32_t ea = expect.r[3] + expect.r[4];
        CHECK(!DequantizeLoad(&expect, 1, ea, false, 0, true, kFpParityPc));
        expect.pc = kFpParityPc + 4u;
        CHECK(FpStatesEqual(actual, expect));
        CHECK(actual.r[3] == base && actual.r[4] == 0x10u);
        CHECK(actual.f[1].ps[0] == 13.0f && actual.f[1].ps[1] == 17.0f);
    }
    {
        const uint32_t base = 0x80210000u;
        g_Memory.Write8(base + 0x18, 19);
        g_Memory.Write8(base + 0x19, 23);
        PPCContext init{};
        InitFpParityContext(init, kFpParityPc, 0);
        init.r[3] = base;
        init.r[4] = 0x18u;
        PPCContext actual = init, expect = init;
        g_Memory.rfiUnwind = false;
        bool returned = false, branched = true;
        CHECK(g_Memory.Step(&actual, &returned, nullptr, &branched, 0x1023204Cu, true)); // psq_lux f1,r3,r4,0,0
        CHECK(!returned && !branched && !g_Memory.rfiUnwind && actual.pc == kFpParityPc + 4u);
        const uint32_t ea = expect.r[3] + expect.r[4];
        CHECK(!DequantizeLoad(&expect, 1, ea, false, 0, true, kFpParityPc));
        expect.r[3] = ea;
        expect.pc = kFpParityPc + 4u;
        CHECK(FpStatesEqual(actual, expect));
        CHECK(actual.r[3] == ea);
    }
    {
        const uint32_t base = 0x80210000u;
        const uint32_t ea = base + 0x20u;
        PPCContext init{};
        InitFpParityContext(init, kFpParityPc, 0);
        init.r[3] = base;
        init.r[4] = 0x20u;
        init.f[1].ps[0] = 21.0f;
        init.f[1].ps[1] = 33.0f;
        init.f[1].d = 21.0;
        PPCContext actual = init, expect = init;
        g_Memory.Write8(ea, 0xA5u); g_Memory.Write8(ea + 1u, 0x5Au);
        g_Memory.rfiUnwind = false;
        bool returned = false, branched = true;
        CHECK(g_Memory.Step(&actual, &returned, nullptr, &branched, 0x1023200Eu, true)); // psq_stx f1,r3,r4,0,0
        CHECK(!returned && !branched && !g_Memory.rfiUnwind && actual.pc == kFpParityPc + 4u);
        const uint8_t act0 = g_Memory.Read8(ea), act1 = g_Memory.Read8(ea + 1u);
        g_Memory.Write8(ea, 0xA5u); g_Memory.Write8(ea + 1u, 0x5Au);
        CHECK(!QuantizeStore(&expect, 1, ea, false, 0, true, kFpParityPc));
        expect.pc = kFpParityPc + 4u;
        CHECK(act0 == g_Memory.Read8(ea) && act1 == g_Memory.Read8(ea + 1u));
        CHECK(act0 == 21 && act1 == 33);
        CHECK(FpStatesEqual(actual, expect));
        CHECK(actual.r[3] == base);
    }
    {
        const uint32_t base = 0x80210000u;
        const uint32_t ea = base + 0x28u;
        PPCContext init{};
        InitFpParityContext(init, kFpParityPc, 0);
        init.r[3] = base;
        init.r[4] = 0x28u;
        init.f[1].ps[0] = 45.0f;
        init.f[1].ps[1] = 67.0f;
        init.f[1].d = 45.0;
        PPCContext actual = init, expect = init;
        g_Memory.Write8(ea, 0x5Au); g_Memory.Write8(ea + 1u, 0xA5u);
        g_Memory.rfiUnwind = false;
        bool returned = false, branched = true;
        CHECK(g_Memory.Step(&actual, &returned, nullptr, &branched, 0x1023204Eu, true)); // psq_stux f1,r3,r4,0,0
        CHECK(!returned && !branched && !g_Memory.rfiUnwind && actual.pc == kFpParityPc + 4u);
        const uint8_t act0 = g_Memory.Read8(ea), act1 = g_Memory.Read8(ea + 1u);
        g_Memory.Write8(ea, 0x5Au); g_Memory.Write8(ea + 1u, 0xA5u);
        CHECK(!QuantizeStore(&expect, 1, ea, false, 0, true, kFpParityPc));
        expect.r[3] = ea;
        expect.pc = kFpParityPc + 4u;
        CHECK(act0 == g_Memory.Read8(ea) && act1 == g_Memory.Read8(ea + 1u));
        CHECK(act0 == 45 && act1 == 67);
        CHECK(FpStatesEqual(actual, expect));
        CHECK(actual.r[3] == ea);
    }

    g_GameContext = savedCtx;
    g_Memory.rfiUnwind = savedRfi;
}

static void TestBranchAndLoadParity() {
    PPCContext savedCtx = g_GameContext;
    const bool savedRfi = g_Memory.rfiUnwind;
    PPCContext& ctx = g_GameContext;
    const uint32_t pc = kFpParityPc;

    // Branch-and-link condizionale non preso: LR invariato.
    {
        ctx.Reset();
        ctx.msr = 0u;
        ctx.pc = pc;
        ctx.cr = 0u;
        ctx.ctr = 7u;
        ctx.lr = 0xDEADBEEFu;
        g_Memory.rfiUnwind = false;
        bool returned = false, branched = true;
        CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x41820009u, true)); // beql +8 (cond falsa)
        CHECK(!returned && !branched && !g_Memory.rfiUnwind);
        CHECK(ctx.pc == pc + 4u && ctx.lr == 0xDEADBEEFu && ctx.ctr == 7u);
    }
    {
        ctx.Reset();
        ctx.msr = 0u;
        ctx.pc = pc;
        ctx.cr = 0u;
        ctx.ctr = 0x80227040u;
        ctx.lr = 0xDEADBEEFu;
        g_Memory.rfiUnwind = false;
        bool returned = false, branched = true;
        CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x4D820421u, true)); // bcctrl (cond falsa)
        CHECK(!returned && !branched && !g_Memory.rfiUnwind);
        CHECK(ctx.pc == pc + 4u && ctx.lr == 0xDEADBEEFu && ctx.ctr == 0x80227040u);
    }

    // bclr/bctr: i due bit bassi di LR/CTR sono ignorati.
    {
        ctx.Reset();
        ctx.msr = 0u;
        ctx.pc = pc;
        ctx.lr = 0x80227043u;
        g_Memory.rfiUnwind = false;
        bool returned = false, branched = true;
        CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x4E800020u, true)); // blr
        CHECK(returned && !branched && !g_Memory.rfiUnwind && ctx.pc == 0x80227040u);
    }
    {
        ctx.Reset();
        ctx.msr = 0u;
        ctx.pc = pc;
        ctx.ctr = 0x80227043u;
        g_Memory.rfiUnwind = false;
        bool returned = false, branched = false;
        CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0x4E800420u, true)); // bctr
        CHECK(!returned && branched && !g_Memory.rfiUnwind && ctx.pc == 0x80227040u);
    }

    // lmw con rA nel range caricato: base fissata una volta (letture sequenziali).
    {
        const uint32_t base = 0x80210000u;
        for (uint32_t reg = 3; reg < 32; ++reg) {
            g_Memory.Write32(base + (reg - 3u) * 4u, 0xC0DE0000u + reg);
        }
        ctx.Reset();
        ctx.msr = 0u;
        ctx.pc = pc;
        ctx.r[3] = base;
        g_Memory.rfiUnwind = false;
        bool returned = false, branched = true;
        CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, 0xB8630000u, true)); // lmw r3, 0(r3)
        CHECK(!returned && !branched && !g_Memory.rfiUnwind && ctx.pc == pc + 4u);
        for (uint32_t reg = 3; reg < 32; ++reg) {
            CHECK(ctx.r[reg] == 0xC0DE0000u + reg);
        }
    }

    // lfs/lfsu/lfsx/lfsux: i bit della lane singola (anche sNaN) restano quelli in memoria.
    {
        const uint32_t base = 0x80211000u;
        const uint32_t snanBits = 0x7F800001u;
        const float snan = std::bit_cast<float>(snanBits);
        const double snanD = (double)snan;
        auto SingleLanesMatch = [&](uint32_t f) {
            return std::bit_cast<uint32_t>(ctx.f[f].ps[0]) == snanBits &&
                   std::bit_cast<uint32_t>(ctx.f[f].ps[1]) == snanBits &&
                   ctx.f[f].u64 == std::bit_cast<uint64_t>(snanD);
        };
        auto RunSingleLoad = [&](uint32_t word, uint32_t off, bool update, uint32_t expectR3, uint32_t ea) {
            g_Memory.Write32(ea, snanBits);
            ctx.Reset();
            ctx.msr = 0x00002000u; // MSR[FP]
            ctx.pc = pc;
            ctx.r[3] = base;
            ctx.r[4] = off;
            g_Memory.rfiUnwind = false;
            bool returned = false, branched = true;
            CHECK(g_Memory.Step(&ctx, &returned, nullptr, &branched, word, true));
            CHECK(!returned && !branched && !g_Memory.rfiUnwind && ctx.pc == pc + 4u);
            CHECK(SingleLanesMatch(1u));
            CHECK(ctx.r[3] == (update ? expectR3 : base));
        };
        RunSingleLoad(0xC0230000u, 0u, false, base, base);                   // lfs f1, 0(r3)
        RunSingleLoad(0xC4230004u, 0u, true, base + 4u, base + 4u);         // lfsu f1, 4(r3)
        RunSingleLoad(0x7C201C2Eu, 0u, false, base, base);                  // lfsx f1, r0, r3
        RunSingleLoad(0x7C23246Eu, 0x10u, true, base + 0x10u, base + 0x10u); // lfsux f1, r3, r4
    }

    g_GameContext = savedCtx;
    g_Memory.rfiUnwind = savedRfi;
}

int main() {
    TestBatSpr();
    TestProgramException();
    TestSprException();
    TestEciwxEcowx();
    TestLswx();
    TestRfiDcbiPriv();
    TestDcbzL();
    TestFpUnavailable();
    TestPsqRfiAndEncodingParity();
    TestReservation();
    TestPixelEngineCtrl();
    TestFpuFpscr();
    TestInterpreterFpParity();
    TestBranchAndLoadParity();
    TestMotionPlus();
    TestSdio();
    TestNet();
    TestKd();
    TestVi();
    TestUsbOh0();
    TestUsbHidVen();
    TestNcd();
    TestMii();
    TestViLetterbox();
    TestViFieldAddressing();
    TestXfbPresentation();
    TestFsNicheIoctls();
    TestEsViewsIoctls();
    TestEsContentIoctls();
    std::printf("ALL SYSTEM-IOS TESTS PASSED\n");
    return 0;
}
