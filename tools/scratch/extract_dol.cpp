// Scratch: extract main.dol and fst.bin from an RVZ image for offline inspection.
#include "rvz_reader.hpp"
#include <cstdio>
#include <vector>

using namespace WiiPort;

int main(int argc, char** argv) {
    if (argc < 4) { std::printf("uso: extract_dol <img.rvz> <out.dol> <out.fst>\n"); return 1; }
    RvzReader r;
    if (!r.Open(argv[1]) || !r.PrepareBoot()) { std::printf("OPEN/PREPARE FALLITA\n"); return 1; }
    std::vector<uint8_t> dol;
    if (!r.ExtractMainDol(dol)) { std::printf("EXTRACT DOL FALLITA\n"); return 1; }
    FILE* f = std::fopen(argv[2], "wb");
    if (!f) return 1;
    std::fwrite(dol.data(), 1, dol.size(), f);
    std::fclose(f);
    f = std::fopen(argv[3], "wb");
    if (!f) return 1;
    std::fwrite(r.fstData.data(), 1, r.fstData.size(), f);
    std::fclose(f);
    std::printf("scritti %zu byte DOL e %zu byte FST\n", dol.size(), r.fstData.size());
    return 0;
}
