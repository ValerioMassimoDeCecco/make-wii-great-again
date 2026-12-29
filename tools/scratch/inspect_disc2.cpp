#include "wbfs_reader.hpp"
#include <cstdio>
#include <vector>
using namespace WiiPort;
static uint32_t Be32(const uint8_t* p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "D:\\Wii\\Need for Speed - Undercover (Europe) (Es,It).rvz";
    DiscImageReader d;
    if (!d.Open(path)) { std::printf("open fail\n"); return 1; }
    std::vector<uint8_t> b(0x60, 0xCC);
    std::printf("ReadPartition(0x2440)=%d\n", d.ReadPartition(0x2440, b.data(), 0x60)?1:0);
    for (int off = 0; off < 0x60; off += 16) {
        std::printf("%04X:", 0x2440+off);
        for (int i=0;i<16;i+=4) std::printf(" %08X", Be32(b.data()+off+i));
        std::printf("  ");
        for (int i=0;i<16;i++) { uint8_t c=b[off+i]; std::printf("%c", (c>=32&&c<127)?c:'.'); }
        std::printf("\n");
    }
    std::printf("bootAndBi2[0x2440-0x3f]:? size=%zu\n", d.bootAndBi2.size());
    return 0;
}
