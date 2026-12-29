#include "rvz_reader.hpp"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>

using namespace WiiPort;

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "D:\\Wii\\Need for Speed - Undercover (Europe) (Es,It).rvz";
    RvzReader r;
    if (!r.Open(path)) { std::printf("OPEN FALLITA\n"); return 1; }
    std::printf("aperto: id=%s titolo=%s wii=%d\n", r.gameId.c_str(), r.gameTitle.c_str(), r.isWiiDisc ? 1 : 0);

    if (!r.PrepareBoot()) { std::printf("PREPARE BOOT FALLITA\n"); return 1; }
    std::printf("partizione=%u gameid=%.6s magic@0x18=0x%08X\n",
        r.partitionIndex, (const char*)r.bootAndBi2.data(), RvzReader::Be32(r.bootAndBi2.data() + 0x18));
    std::printf("titolo='%s'\n", (const char*)r.bootAndBi2.data() + 0x20);
    std::printf("dolOffsetInPart=0x%llX fstOffsetInPart=0x%llX fstSize=0x%llX partDataDiscOffset=0x%llX\n",
        (unsigned long long)r.dolOffsetInPart, (unsigned long long)r.fstOffsetInPart,
        (unsigned long long)r.fstSize, (unsigned long long)r.partDataDiscOffset);

    // FST Wii: voce 0 = directory radice; word2 = numero totale di voci.
    // String table = voci*12 + (nameOffset & 0xFFFFFF).
    if (r.fstData.size() >= 12) {
        uint32_t total = RvzReader::Be32(r.fstData.data() + 8);
        std::printf("FST: %zu byte, voci totali=%u\n", r.fstData.size(), total);
        if (total >= 2 && (size_t)total * 12 + 12 <= r.fstData.size() + 12 && (size_t)total * 12 <= r.fstData.size()) {
            for (uint32_t i = 0; i < total && i < 12; ++i) {
                const uint8_t* e = r.fstData.data() + (size_t)i * 12;
                uint32_t w0 = RvzReader::Be32(e);
                bool isDir = (w0 & 0xFF000000u) != 0;
                uint32_t nameOff = (uint32_t)total * 12 + (w0 & 0xFFFFFFu);
                uint32_t w1 = RvzReader::Be32(e + 4);
                uint32_t w2 = RvzReader::Be32(e + 8);
                const char* name = (nameOff < r.fstData.size())
                    ? (const char*)r.fstData.data() + nameOff : "?";
                if (isDir)
                    std::printf("  fst[%u] DIR  %s (parent=%u next=%u)\n", i, name, w1, w2);
                else
                    std::printf("  fst[%u] FILE %s off=0x%X size=0x%X\n", i, name, w1 << 2, w2);
            }
        }
    } else {
        std::printf("FST assente o troppo piccolo\n");
    }

    std::vector<uint8_t> dol;
    if (!r.ExtractMainDol(dol)) { std::printf("EXTRACT DOL FALLITA\n"); return 1; }
    std::printf("DOL estratto: %zu byte (0x%zX)\n", dol.size(), dol.size());
    if (dol.size() < 0xE4) { std::printf("DOL troppo piccolo\n"); return 1; }
    uint32_t nSec = 0;
    for (int i = 0; i < 7; ++i) {
        uint32_t off = RvzReader::Be32(dol.data() + i * 4);
        uint32_t addr = RvzReader::Be32(dol.data() + 72 + i * 4);
        uint32_t sz = RvzReader::Be32(dol.data() + 144 + i * 4);
        if (sz) ++nSec;
        if (sz) std::printf("  text%d off=0x%06X addr=0x%08X sz=0x%06X\n", i, off, addr, sz);
    }
    for (int i = 0; i < 11; ++i) {
        uint32_t off = RvzReader::Be32(dol.data() + 28 + i * 4);
        uint32_t addr = RvzReader::Be32(dol.data() + 100 + i * 4);
        uint32_t sz = RvzReader::Be32(dol.data() + 172 + i * 4);
        if (sz) ++nSec;
        if (sz) std::printf("  data%d off=0x%06X addr=0x%08X sz=0x%06X\n", i, off, addr, sz);
    }
    std::printf("bss=0x%08X bssSize=0x%X entry=0x%08X sezioni non vuote=%u\n",
        RvzReader::Be32(dol.data() + 0xD8), RvzReader::Be32(dol.data() + 0xDC),
        RvzReader::Be32(dol.data() + 0xE0), nSec);
    uint32_t off0 = RvzReader::Be32(dol.data());
    std::printf("primi byte text0: ");
    for (uint32_t i = 0; i < 16 && off0 + i < dol.size(); ++i) std::printf("%02X", dol[off0 + i]);
    std::printf("\nOK\n");
    return 0;
}
