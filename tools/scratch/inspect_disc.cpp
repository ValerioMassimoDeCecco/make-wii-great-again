#include "wbfs_reader.hpp"
#include <cstdio>
#include <vector>
using namespace WiiPort;
static uint32_t Be32(const uint8_t* p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "D:\\Wii\\Need for Speed - Undercover (Europe) (Es,It).rvz";
    DiscImageReader d;
    if (!d.Open(path)) { std::printf("open fail\n"); return 1; }
    std::printf("isWii=%d isRvz=%d gameId=%s dataPartOffset=0x%llX bootAndBi2=%zu fst=%zu\n",
        d.isWiiDisc?1:0, d.isRvz?1:0, d.gameId.c_str(), (unsigned long long)d.dataPartOffset, d.bootAndBi2.size(), d.fstData.size());
    if (d.bootAndBi2.size() >= 0x440 + 0x40 + 0x34) {
        const uint8_t* bi2 = d.bootAndBi2.data() + 0x440;
        std::printf("bi2 magic=%08X size=%u bi2[0x30]=%08X bi2[0x34]=%08X\n", Be32(bi2), Be32(bi2+4), Be32(bi2+0x30), Be32(bi2+0x34));
    }
    for (uint64_t off : {0x0ULL, 0x2440ULL, 0x118280000ULL, 0x11827FFE0ULL, 0x11827FFC0ULL, 0x118240000ULL, 0x118200000ULL, 0x118000000ULL}) {
        std::vector<uint8_t> buf(0x20, 0xCC);
        bool ok = d.ReadDisc(off, buf.data(), 0x20);
        std::printf("ReadDisc(0x%llX) ok=%d bytes:", (unsigned long long)off, ok?1:0);
        for (int i=0;i<32;i++) std::printf(" %02X", buf[i]);
        std::printf("\n");
    }
    return 0;
}
