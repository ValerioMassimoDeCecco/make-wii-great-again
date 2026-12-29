// Scratch: dump FST entries (and raw first bytes) of an RVZ image.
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
    if (!r.Open(path) || !r.PrepareBoot()) { std::printf("OPEN/PREPARE FALLITA\n"); return 1; }
    std::printf("fstData=%zu byte @part 0x%llX\n", r.fstData.size(), (unsigned long long)r.fstOffsetInPart);
    std::printf("raw primi 64 byte:");
    for (size_t i = 0; i < r.fstData.size() && i < 64; ++i) std::printf(" %02X", r.fstData[i]);
    std::printf("\n");
    if (r.fstData.size() >= 12) {
        uint32_t w0 = RvzReader::Be32(r.fstData.data());
        uint32_t w1 = RvzReader::Be32(r.fstData.data() + 4);
        uint32_t w2 = RvzReader::Be32(r.fstData.data() + 8);
        std::printf("entry0: w0=0x%08X w1=0x%08X w2=0x%08X\n", w0, w1, w2);
        uint32_t total = w2;
        if (total >= 1 && (uint64_t)total * 12 <= r.fstData.size()) {
            const char* strTab = (const char*)r.fstData.data() + (uint64_t)total * 12;
            size_t strSize = r.fstData.size() - (uint64_t)total * 12;
            std::vector<std::string> stack;
            std::vector<uint32_t> ends;
            stack.push_back("");
            ends.push_back(total);
            for (uint32_t i = 1; i < total; ++i) {
                while (ends.size() > 1 && i >= ends.back()) { ends.pop_back(); stack.pop_back(); }
                const uint8_t* e = r.fstData.data() + (size_t)i * 12;
                uint32_t e0 = RvzReader::Be32(e), e1 = RvzReader::Be32(e + 4), e2 = RvzReader::Be32(e + 8);
                bool isDir = (e0 & 0xFF000000u) != 0;
                uint32_t nameOff = e0 & 0xFFFFFFu;
                std::string name = nameOff < strSize ? std::string(strTab + nameOff) : std::string("?");
                if (isDir) {
                    std::printf("[%3u] DIR  %s/%s parent=%u next=%u\n", i, stack.back().c_str(), name.c_str(), e1, e2);
                    stack.push_back(stack.back() + "/" + name);
                    ends.push_back(e2);
                } else {
                    std::printf("[%3u] FILE %s/%s off=0x%llX size=0x%X (%u)\n", i, stack.back().c_str(), name.c_str(),
                                (unsigned long long)e1 << 2, e2, e2);
                }
            }
        } else {
            std::printf("total=%u non plausibile per fstData=%zu\n", total, r.fstData.size());
        }
    }
    return 0;
}
