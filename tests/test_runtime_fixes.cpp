// Regression test issue #16: default/read registri VI per cube.dol e sidecar
// game_path per eseguibile (isolamento tra giochi compilati nello stesso workspace).
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
#include "wii_runtime.hpp"

namespace fs = std::filesystem;
namespace WiiPort { PPCContext g_GameContext; }
using namespace WiiPort;

#define CHECK(expr) do { \
    if (!(expr)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        std::exit(1); \
    } \
} while (0)

static void WriteU32BE(std::vector<uint8_t>& bytes, size_t off, uint32_t v) {
    bytes[off + 0] = (uint8_t)(v >> 24);
    bytes[off + 1] = (uint8_t)(v >> 16);
    bytes[off + 2] = (uint8_t)(v >> 8);
    bytes[off + 3] = (uint8_t)v;
}

static void WriteMinimalDol(const fs::path& path, uint32_t entry) {
    std::vector<uint8_t> bytes(0x104, 0);
    WriteU32BE(bytes, 0x00, 0x100);        // text0 file offset
    WriteU32BE(bytes, 0x48, 0x80004000);   // text0 address
    WriteU32BE(bytes, 0x90, 4);            // text0 size
    WriteU32BE(bytes, 0xE0, entry);        // entry point
    WriteU32BE(bytes, 0x100, 0x4E800020);  // blr
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    CHECK(f.good());
    f.write(reinterpret_cast<const char*>(bytes.data()), (std::streamsize)bytes.size());
    CHECK(f.good());
}

static void WriteText(const fs::path& path, const std::string& text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    CHECK(f.good());
    f.write(text.data(), (std::streamsize)text.size());
    CHECK(f.good());
}

static void TestViRegisters() {
    auto rt = std::make_unique<NativeWiiRuntime>();
    rt->Reset();

    // Default NTSC 480i: cube.dol legge VI_VERT_TIMING (ACV=240) e VI_CLOCK=0,
    // raddoppia ACV a 480 e accetta il valore nel range [240,576].
    const uint32_t vert = rt->Read16(0xCC002000);
    CHECK(vert == 0x0F06);
    CHECK(rt->Read32(0xCC002000) == 0x0F060001u); // DCR default = 1
    uint32_t active = (vert >> 4) & 0x3FFu;
    CHECK(rt->Read16(0xCC00206C) == 0);
    CHECK(rt->Read32(0xCC00206C) == 0x00000001u); // DTV_STATUS = 1
    if ((rt->Read16(0xCC00206C) & 1u) == 0) active <<= 1;
    CHECK(active == 480);
    CHECK(rt->Read16(0xCC00206E) == 1);

    // Registri timing: letture 16-bit coerenti con write 16/32-bit.
    rt->Write16(0xCC002000, 0x1E06);
    CHECK(rt->Read16(0xCC002000) == 0x1E06);
    rt->Write32(0xCC002004, 0x12345678u);
    CHECK(rt->Read16(0xCC002004) == 0x1234);
    CHECK(rt->Read16(0xCC002006) == 0x5678);
    CHECK(rt->Read32(0xCC002004) == 0x12345678u);
    rt->Write32(0xCC002008, 0x9ABCDEF0u);
    CHECK(rt->Read16(0xCC002008) == 0x9ABC);
    CHECK(rt->Read16(0xCC00200A) == 0xDEF0);
    CHECK(rt->Read32(0xCC002008) == 0x9ABCDEF0u);
    rt->Write32(0xCC00200C, 0x11223344u);
    CHECK(rt->Read16(0xCC00200C) == 0x1122);
    CHECK(rt->Read16(0xCC00200E) == 0x3344);
    CHECK(rt->Read32(0xCC00200C) == 0x11223344u);
    rt->Write32(0xCC002010, 0x55667788u);
    CHECK(rt->Read16(0xCC002010) == 0x5566);
    CHECK(rt->Read16(0xCC002012) == 0x7788);
    CHECK(rt->Read32(0xCC002010) == 0x55667788u);

    // VI_CLOCK 16/32-bit.
    rt->Write16(0xCC00206C, 0x0001);
    CHECK(rt->Read16(0xCC00206C) == 1);
    CHECK(rt->Read32(0xCC00206C) == 0x00010001u);
    rt->Write32(0xCC00206C, 0x12340000u);
    CHECK(rt->Read16(0xCC00206C) == 0x1234);
    CHECK(rt->Read32(0xCC00206C) == 0x12340001u);

    // XFB 32-bit: lettura combinata hi@+0 / lo@+2, anche con valore < 64K.
    rt->Write32(0xCC00201C, 0x000B8E20u);
    CHECK(rt->Read16(0xCC00201C) == 0x000B);
    CHECK(rt->Read16(0xCC00201E) == 0x8E20);
    CHECK(rt->Read32(0xCC00201C) == 0x000B8E20u);
    CHECK(rt->viTopFb == 0x000B8E20u);
    rt->Write32(0xCC002024, 0x00001220u);
    CHECK(rt->Read32(0xCC002024) == 0x00001220u);
    CHECK(rt->viBottomFb == 0x00001220u);
}

static void TestGamePathIsolation() {
    Log("[TEST] runtime fixes: path isolation");
    const fs::path oldCwd = fs::current_path();
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path tmp = fs::temp_directory_path() /
                         ("make-wii-great-again_runtime_fixes_" + std::to_string((long long)stamp));
    fs::create_directories(tmp);
    fs::current_path(tmp);

    const std::string stem = RuntimePathStem(RuntimeSelfExePath());
    CHECK(!stem.empty());

    WriteMinimalDol(tmp / "legacy.dol", 0x80004000);
    WriteMinimalDol(tmp / "sidecar.dol", 0x80004004);
    WriteMinimalDol(tmp / "stem.dol", 0x80004008);
    WriteText(tmp / "game_path.txt", (tmp / "legacy.dol").string());
    fs::copy_file(tmp / "legacy.dol", tmp / "boot.dol", fs::copy_options::overwrite_existing);

    auto rt = std::make_unique<NativeWiiRuntime>();
    DolExecutable loaded;

    // Fallback legacy: solo game_path.txt.
    CHECK(rt->LoadDol("", &loaded));
    CHECK(loaded.entryPoint == 0x80004000);

    // Sidecar per-eseguibile ha priorita' su game_path.txt condiviso.
    WriteText(tmp / (stem + ".game_path.txt"), (tmp / "sidecar.dol").string());
    CHECK(rt->LoadDol("", &loaded));
    CHECK(loaded.entryPoint == 0x80004004);

    // Senza sidecar, <stem>.dol vince su boot.dol e game_path.txt legacy.
    fs::remove(tmp / (stem + ".game_path.txt"));
    fs::copy_file(tmp / "stem.dol", tmp / (stem + ".dol"), fs::copy_options::overwrite_existing);
    CHECK(rt->LoadDol("", &loaded));
    CHECK(loaded.entryPoint == 0x80004008);

    // Senza <stem>.dol si torna al legacy.
    fs::remove(tmp / (stem + ".dol"));
    CHECK(rt->LoadDol("", &loaded));
    CHECK(loaded.entryPoint == 0x80004000);

    // Il path esplicito (argv[1]/WII_GAME_PATH) vince sempre.
    WriteText(tmp / (stem + ".game_path.txt"), (tmp / "sidecar.dol").string());
    CHECK(rt->LoadDol((tmp / "stem.dol").string(), &loaded));
    CHECK(loaded.entryPoint == 0x80004008);

    fs::current_path(oldCwd);
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

int main() {
    TestViRegisters();
    TestGamePathIsolation();
    std::puts("ALL RUNTIME FIXES TESTS PASSED");
    return 0;
}
