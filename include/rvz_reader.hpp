#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <openssl/evp.h>
#endif
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>
#include <iostream>
#include "wii_types.hpp"

namespace WiiPort {

// Lettore per immagini disco Wii in formato RVZ (Dolphin / Wii Backup Fusion).
// Supporta compressione None (dati dei gruppi non compressi, eventualmente
// codificati con lo schema "RVZ packing").
//
// Layout di un'immagine Wii (vedi docs/WiaAndRvz.md di Dolphin):
//  - disco grezzo: aree raw (header disco, tabelle, filler) memorizzate
//    direttamente, suddivise in chunk di dChunkSize byte;
//  - partizioni: header (ticket/TMD/H3) NON memorizzato; i gruppi contengono i
//    dati delle partizioni gia' decifrati e senza aree hash (0x7C00 byte di
//    dati ogni 0x8000 byte di settore). Ogni gruppo e' preceduto da una lista
//    di eccezioni hash (u16 count + count*22 byte, padding a 4 byte) e puo'
//    essere codificato con lo stream "packed" (record literal / junk PRNG).
//
// La partizione di gioco viene scelta in PrepareBoot() come la partizione con
// piu' settori dotata di boot+bi2 valido (la partizione 0 puo' essere quella
// di aggiornamento). Gli offset DOL/FST sono in "spazio dati partizione"
// (settori * 0x7C00), coerente con ReadWiiDecrypted di Dolphin.
class RvzReader {
public:
    static constexpr uint64_t SECTOR_SIZE = 0x8000ULL;   // 32 KB settore Wii
    static constexpr uint64_t HASH_SIZE = 0x400ULL;      // 1 KB area hash
    static constexpr uint64_t DATA_SIZE = SECTOR_SIZE - HASH_SIZE; // 0x7C00
    static constexpr uint64_t GROUP_DATA_SIZE = 64ULL * DATA_SIZE; // 2 MiB dati

    bool isOpen = false;
    bool isWiiDisc = false;
    bool isPartitionEncrypted = false;
    std::string gameId;
    std::string gameTitle;
    uint32_t partitionIndex = 0;
    uint64_t dolOffsetInPart = 0;
    uint64_t fstOffsetInPart = 0;
    uint64_t fstSize = 0;
    uint64_t partDataDiscOffset = 0; // inizio area dati (settore) della partizione scelta
    std::vector<uint8_t> bootAndBi2;
    std::vector<uint8_t> fstData;

private:
    std::string path;
    std::FILE* file = nullptr;

    // File head (0x48)
    uint32_t fvMagic = 0, fvVersion = 0, fvVersionCompatible = 0, fvDiscSize = 0;
    uint8_t fvDiscHash[20] = {};
    uint64_t fvIsoFileSize = 0, fvRvzFileSize = 0;
    uint8_t fvFileHeadHash[20] = {};

    // Disc struct (0xDC)
    uint32_t dDiscType = 0, dCompression = 0, dComprLevel = 0, dChunkSize = 0;
    uint8_t dHeader[0x80] = {};
    uint32_t dNumPart = 0, dPartSize = 0;
    uint64_t dPartOff = 0;
    uint8_t dPartHash[20] = {};
    uint32_t dNumRawData = 0;
    uint64_t dRawDataOff = 0;
    uint32_t dRawDataSize = 0;
    uint32_t dNumGroup = 0;
    uint64_t dGroupOff = 0;
    uint32_t dGroupSize = 0;
    uint8_t dComprDataLen = 0;
    uint8_t dComprData[7] = {};

    // Partizioni
    struct PartData { uint32_t firstSector, numSector, groupIndex, numGroup; };
    struct PartEntry {
        uint8_t key[16];
        PartData data[2];
    };
    std::vector<PartEntry> parts;

    // Raw data table (offset/dimensione gia' allineati al settore)
    struct RawEntry {
        uint64_t rawDataOff, rawDataSize;
        uint32_t groupIndex, numGroup;
    };
    std::vector<RawEntry> raws;

    // Group table
    struct GroupEntry {
        uint32_t offset, size, packedSize;
        bool compressed() const { return (size & 0x80000000u) != 0; }
        uint32_t dataSize() const { return size & 0x7FFFFFFFu; }
        uint64_t fileOffset() const { return (uint64_t)offset << 2; }
    };
    std::vector<GroupEntry> groups;

    static inline uint32_t ReadBE32(const uint8_t* p) {
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
               ((uint32_t)p[2] << 8) | (uint32_t)p[3];
    }
    static inline uint64_t ReadBE64(const uint8_t* p) {
        return ((uint64_t)ReadBE32(p) << 32) | ReadBE32(p + 4);
    }
    static inline uint16_t ReadBE16(const uint8_t* p) {
        return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
    }
public:
    static uint32_t Be32(const uint8_t* p) { return ReadBE32(p); }
    static uint16_t Be16(const uint8_t* p) { return ReadBE16(p); }
    uint64_t IsoSize() const { return fvIsoFileSize; }

private:
    bool RawFileRead(uint64_t offset, void* dst, uint32_t size) const {
        if (!file) return false;
#ifdef _WIN32
        if (_fseeki64(file, (__int64)offset, SEEK_SET) != 0) return false;
#else
        if (fseeko(file, (off_t)offset, SEEK_SET) != 0) return false;
#endif
        uint8_t* out = reinterpret_cast<uint8_t*>(dst);
        uint32_t total = 0;
        while (total < size) {
            size_t got = std::fread(out + total, 1, size - total, file);
            if (got == 0) return false;
            total += (uint32_t)got;
        }
        return true;
    }

public:
    static bool AesCbcDecryptOneShot(const uint8_t key[16], const uint8_t ivIn[16],
                                     const uint8_t* src, uint8_t* dst, uint32_t len) {
#ifdef _WIN32
        BCRYPT_ALG_HANDLE hAlg = nullptr;
        BCRYPT_KEY_HANDLE hKey = nullptr;
        if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) return false;
        bool ok = false;
        const wchar_t mode[] = BCRYPT_CHAIN_MODE_CBC;
        if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE, (PUCHAR)mode, sizeof(mode), 0) == 0 &&
            BCryptGenerateSymmetricKey(hAlg, &hKey, nullptr, 0, const_cast<PUCHAR>(key), 16, 0) == 0) {
            uint8_t iv[16];
            std::memcpy(iv, ivIn, 16);
            ULONG outLen = 0;
            ok = (BCryptDecrypt(hKey, const_cast<PUCHAR>(src), len, nullptr, iv, 16, dst, len, &outLen, 0) == 0);
            BCryptDestroyKey(hKey);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return ok;
#else
        EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
        if (!ctx) return false;
        bool ok = false;
        if (EVP_DecryptInit_ex(ctx, EVP_aes_128_cbc(), nullptr, key, ivIn) == 1 &&
            EVP_CIPHER_CTX_set_padding(ctx, 0) == 1) {
            int outLen = 0, finalLen = 0;
            ok = EVP_DecryptUpdate(ctx, dst, &outLen, src, (int)len) == 1 &&
                 EVP_DecryptFinal_ex(ctx, dst + outLen, &finalLen) == 1 &&
                 (uint32_t)(outLen + finalLen) == len;
        }
        EVP_CIPHER_CTX_free(ctx);
        return ok;
#endif
    }

    // ---------- Generatore Lagged-Fibonacci (porta fedele di Dolphin) ----------
    struct LaggedFibonacci {
        static constexpr size_t K = 521, J = 32, SEED = 17;
        uint32_t buf[K];
        size_t pos = 0; // byte posizione dentro il buffer (0 .. K*4-1)

        void SetSeed(const uint8_t* seed) {
            pos = 0;
            for (size_t i = 0; i < SEED; ++i)
                buf[i] = Be32(seed + i * 4); // BE -> host
            Initialize();
        }

        void Initialize() {
            for (size_t i = SEED; i < K; ++i)
                buf[i] = ((buf[i - 17] << 23) & 0xFFFFFFFFu) ^ (buf[i - 16] >> 9) ^ buf[i - 1];
            for (auto& x : buf) {
                uint32_t v = (x & 0xFF00FFFFu) | ((x >> 2) & 0x00FF0000u);
                x = ((v >> 24) & 0xFFu) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | ((v << 24) & 0xFF000000u);
            }
            for (size_t i = 0; i < 4; ++i) Forward();
        }

        void Forward() {
            for (size_t i = 0; i < J; ++i) buf[i] ^= buf[i + K - J];
            for (size_t i = J; i < K; ++i) buf[i] ^= buf[i - J];
        }

        void Advance(size_t count) {
            pos += count;
            while (pos >= K * 4u) { Forward(); pos -= K * 4u; }
        }

        void GetBytes(size_t count, uint8_t* out) {
            while (count > 0) {
                size_t len = std::min(count, K * 4u - pos);
                std::memcpy(out, reinterpret_cast<uint8_t*>(buf) + pos, len);
                pos += len;
                count -= len;
                out += len;
                if (pos == K * 4u) { Forward(); pos = 0; }
            }
        }
    };

    // ---------- Decodifica di un gruppo ----------
    // 'partition' indica se il gruppo appartiene a una partizione (presenza
    // delle liste di eccezioni hash). 'groupStart' e' l'offset in byte
    // dell'inizio del gruppo nell'area (dati partizione o area raw), usato
    // per avanzare il PRNG dei record junk (offset % 0x8000).
    // Per i gruppi "zero" (data_size == 0) restituisce out vuoto: il chiamante
    // deve riempire di zeri.
    bool DecodeGroup(uint32_t gi, bool partition, uint64_t groupStart,
                     uint32_t expectedSize, std::vector<uint8_t>& out) const {
        out.clear();
        if (gi >= groups.size()) return false;
        const GroupEntry& g = groups[gi];
        const uint32_t storedSize = g.dataSize();
        if (storedSize == 0) return true; // gruppo zero

        std::vector<uint8_t> raw(storedSize);
        if (!RawFileRead(g.fileOffset(), raw.data(), storedSize)) return false;
        // compression=None: anche con il bit 31 impostato i dati sono non compressi.
        if (g.compressed() && dCompression != 0) return false;

        size_t pos = 0;
        if (partition) {
            const uint32_t exceptionLists =
                std::max<uint32_t>(1u, (uint32_t)(dChunkSize / GROUP_DATA_SIZE));
            for (uint32_t l = 0; l < exceptionLists; ++l) {
                if (pos + 2 > raw.size()) return false;
                const uint16_t count = ReadBE16(raw.data() + pos);
                pos += 2;
                const size_t skip = (size_t)count * 22;
                if (pos + skip > raw.size()) return false;
                pos += skip;
            }
            // Padding a 4 byte dopo l'ultima lista (solo compressione None).
            pos = (pos + 3u) & ~(size_t)3u;
            if (pos > raw.size()) return false;
        }

        if (g.packedSize != 0) {
            if (expectedSize) out.reserve(expectedSize);
            while (pos + 4 <= raw.size()) {
                const uint32_t rec = ReadBE32(raw.data() + pos);
                pos += 4;
                const bool junk = (rec & 0x80000000u) != 0;
                const uint32_t count = rec & 0x7FFFFFFFu;
                if (junk) {
                    if (pos + 68 > raw.size()) return false;
                    LaggedFibonacci lfg;
                    lfg.SetSeed(raw.data() + pos);
                    pos += 68;
                    lfg.Advance((size_t)((groupStart + out.size()) % SECTOR_SIZE));
                    const size_t old = out.size();
                    out.resize(old + count);
                    lfg.GetBytes(count, out.data() + old);
                } else {
                    if (pos + count > raw.size()) return false;
                    out.insert(out.end(), raw.begin() + (ptrdiff_t)pos,
                               raw.begin() + (ptrdiff_t)(pos + count));
                    pos += count;
                }
            }
            return true;
        }

        out.assign(raw.begin() + (ptrdiff_t)pos, raw.end());
        return true;
    }

    // Copia 'chunk' byte da gdata a partire da 'goff', riempiendo di zeri
    // l'eventuale parte mancante (gruppo zero o troncato).
    static void CopyWithZeroFill(uint8_t* dst, const std::vector<uint8_t>& gdata,
                                 uint64_t goff, uint32_t chunk) {
        if (chunk == 0) return;
        size_t avail = 0;
        if (goff < gdata.size()) {
            uint64_t rem = (uint64_t)gdata.size() - goff;
            avail = (size_t)std::min<uint64_t>(chunk, rem);
            std::memcpy(dst, gdata.data() + (size_t)goff, avail);
        }
        if (avail < chunk) std::memset(dst + avail, 0, chunk - avail);
    }

    // ---------- Lettura area raw ----------
    bool ReadRawRange(const RawEntry& r, uint64_t rel, void* dst, uint32_t size) const {
        const uint64_t csize = dChunkSize; // byte di disco per gruppo raw
        uint8_t* out = reinterpret_cast<uint8_t*>(dst);
        uint32_t done = 0;
        while (done < size) {
            const uint64_t cur = rel + done;
            const uint64_t gi64 = cur / csize;
            if (gi64 >= r.numGroup) {
                std::memset(out + done, 0, size - done);
                done = size;
                break;
            }
            const uint32_t gi = r.groupIndex + (uint32_t)gi64;
            const uint64_t goff = cur % csize;
            const uint64_t groupRemaining = std::min<uint64_t>(csize, r.rawDataSize - gi64 * csize);
            const uint32_t chunk = (uint32_t)std::min<uint64_t>(size - done, groupRemaining - goff);
            if (chunk == 0) break;
            std::vector<uint8_t> gdata;
            if (!DecodeGroup(gi, false, gi64 * csize, (uint32_t)groupRemaining, gdata)) return false;
            CopyWithZeroFill(out + done, gdata, goff, chunk);
            done += chunk;
        }
        return done == size;
    }

    // Lettura in spazio disco ISO (solo aree raw; le aree partizione vengono
    // riempite di zeri: per i dati di partizione usare ReadPartitionData).
    bool ReadDiscRange(uint64_t discOffset, void* dst, uint32_t size) const {
        uint8_t* out = reinterpret_cast<uint8_t*>(dst);
        uint32_t done = 0;
        while (done < size) {
            const uint64_t cur = discOffset + done;
            bool found = false;
            uint64_t nextStart = ~0ULL;
            for (const auto& r : raws) {
                if (cur >= r.rawDataOff && cur < r.rawDataOff + r.rawDataSize) {
                    const uint64_t rel = cur - r.rawDataOff;
                    const uint32_t chunk = (uint32_t)std::min<uint64_t>(
                        (uint64_t)(size - done), r.rawDataOff + r.rawDataSize - cur);
                    if (!ReadRawRange(r, rel, out + done, chunk)) return false;
                    done += chunk;
                    found = true;
                    break;
                }
                if (r.rawDataOff > cur && r.rawDataOff < nextStart) nextStart = r.rawDataOff;
            }
            if (found) continue;
            uint64_t end = (nextStart == ~0ULL) ? (discOffset + size) : std::min<uint64_t>(nextStart, discOffset + size);
            uint32_t chunk = (uint32_t)(end - cur);
            if (chunk == 0) chunk = size - done;
            std::memset(out + done, 0, chunk);
            done += chunk;
        }
        return true;
    }

    // ---------- Lettura dati di partizione (spazio dati decifrato) ----------
    // 'rel' e' relativo all'inizio dei dati della partizione (settore 0 dei
    // dati, cioe' boot.bin); ogni settore contribuisce 0x7C00 byte.
    bool ReadSegmentRange(const PartEntry& p, int seg, uint64_t rel, void* dst, uint32_t size) const {
        const uint64_t csizePart = (uint64_t)dChunkSize / SECTOR_SIZE * DATA_SIZE;
        if (csizePart == 0) return false;
        const uint32_t giBase = p.data[seg].groupIndex;
        const uint32_t numSegGroups = p.data[seg].numGroup;
        const uint64_t segDataOff =
            (uint64_t)(p.data[seg].firstSector - p.data[0].firstSector) * DATA_SIZE;
        const uint64_t segSize = (uint64_t)p.data[seg].numSector * DATA_SIZE;
        uint8_t* out = reinterpret_cast<uint8_t*>(dst);
        uint32_t done = 0;
        while (done < size) {
            const uint64_t cur = rel + done;
            const uint64_t gi64 = cur / csizePart;
            if (gi64 >= numSegGroups) return false;
            const uint32_t gi = giBase + (uint32_t)gi64;
            const uint64_t goff = cur % csizePart;
            const uint32_t expected = (uint32_t)std::min<uint64_t>(
                csizePart, segSize - gi64 * csizePart);
            const uint32_t chunk = (uint32_t)std::min<uint64_t>(
                (uint64_t)(size - done), csizePart - goff);
            std::vector<uint8_t> gdata;
            if (!DecodeGroup(gi, true, segDataOff + gi64 * csizePart, expected, gdata))
                return false;
            CopyWithZeroFill(out + done, gdata, goff, chunk);
            done += chunk;
        }
        return done == size;
    }

    bool ReadPartitionData(uint64_t rel, void* dst, uint32_t size) const {
        if (!isOpen || partitionIndex >= parts.size()) return false;
        const PartEntry& p = parts[partitionIndex];
        uint64_t segOff[2] = {0, 0}, segSize[2] = {0, 0};
        for (int s = 0; s < 2; ++s) {
            if (p.data[s].numSector == 0) continue;
            segOff[s] = (uint64_t)(p.data[s].firstSector - p.data[0].firstSector) * DATA_SIZE;
            segSize[s] = (uint64_t)p.data[s].numSector * DATA_SIZE;
        }
        uint8_t* out = reinterpret_cast<uint8_t*>(dst);
        uint32_t done = 0;
        while (done < size) {
            const uint64_t cur = rel + done;
            int found = -1;
            for (int s = 0; s < 2; ++s) {
                if (segSize[s] && cur >= segOff[s] && cur < segOff[s] + segSize[s]) {
                    found = s;
                    break;
                }
            }
            uint32_t chunk = 0;
            if (found < 0) {
                uint64_t next = ~0ULL;
                for (int s = 0; s < 2; ++s)
                    if (segSize[s] && segOff[s] > cur) next = std::min(next, segOff[s]);
                uint64_t end = (next == ~0ULL) ? (rel + size) : std::min<uint64_t>(next, rel + size);
                chunk = (uint32_t)(end - cur);
                if (chunk == 0) chunk = size - done;
                std::memset(out + done, 0, chunk);
            } else {
                const uint64_t localRel = cur - segOff[found];
                chunk = (uint32_t)std::min<uint64_t>(
                    (uint64_t)(size - done), segOff[found] + segSize[found] - cur);
                if (!ReadSegmentRange(p, found, localRel, out + done, chunk)) return false;
            }
            done += chunk;
        }
        return true;
    }

    // Validazione header DOL (0xE4 byte; entry point a 0xE0, bss a 0xD8/0xDC).
    static bool ValidateDolHeader(const uint8_t* hdr, uint32_t& outMaxEnd) {
        uint32_t maxEnd = 0x100;
        int nSec = 0;
        uint32_t maxSecSz = 0;
        bool ok = false;
        for (int i = 0; i < 18; ++i) {
            const uint32_t off = ReadBE32(hdr + i * 4);
            const uint32_t sz = ReadBE32(hdr + 144 + i * 4);
            if (sz == 0) continue;
            if (off < 0x100 || off > 64u * 1024 * 1024) continue;
            if ((uint64_t)off + sz > 64ull * 1024 * 1024) continue;
            if (off + sz > maxEnd) maxEnd = off + sz;
            ok = true;
            ++nSec;
            if (sz > maxSecSz) maxSecSz = sz;
        }
        const uint32_t entry = ReadBE32(hdr + 0xE0);
        const uint32_t entryTop = entry & 0xFC000000u;
        const bool entryOk = (entryTop == 0x80000000u) || (entryTop == 0x90000000u) ||
                             (entryTop == 0x00000000u) || (entryTop == 0x10000000u);
        if (!ok || !entryOk || maxEnd <= 0x100 || maxEnd > 64u * 1024 * 1024) return false;
        if (nSec < 2 || maxSecSz <= 0x1000) return false;
        outMaxEnd = maxEnd;
        return true;
    }

    bool ExtractAt(uint64_t relOff, std::vector<uint8_t>& outDol) const {
        uint8_t hdr[0x100] = {};
        if (!ReadPartitionData(relOff, hdr, sizeof(hdr))) return false;
        uint32_t maxEnd = 0;
        if (!ValidateDolHeader(hdr, maxEnd)) return false;
        outDol.assign(maxEnd, 0);
        if (!ReadPartitionData(relOff, outDol.data(), maxEnd)) return false;
        return true;
    }

public:
    ~RvzReader() { Close(); }
    void Close() {
        isOpen = false;
        if (file) { std::fclose(file); file = nullptr; }
    }

    static bool IsRvz(const std::string& path) {
        std::string low = path;
        std::transform(low.begin(), low.end(), low.begin(), ::tolower);
        return low.size() >= 4 && low.substr(low.size() - 4) == ".rvz";
    }

    bool Open(const std::string& p) {
        Close();
        path = p;
        file = std::fopen(p.c_str(), "rb");
        if (!file) { std::cerr << "[RVZ] Impossibile aprire " << p << "\n"; return false; }

        uint8_t buf[0x48];
        if (!RawFileRead(0, buf, 0x48)) { Close(); return false; }
        fvMagic = ReadBE32(buf);
        fvVersion = ReadBE32(buf + 4);
        fvVersionCompatible = ReadBE32(buf + 8);
        fvDiscSize = ReadBE32(buf + 12);
        std::memcpy(fvDiscHash, buf + 16, 20);
        fvIsoFileSize = ReadBE64(buf + 0x24);
        fvRvzFileSize = ReadBE64(buf + 0x2C);
        std::memcpy(fvFileHeadHash, buf + 0x34, 20);
        if (fvMagic != 0x52565a01u) { std::cerr << "[RVZ] Magic non valido\n"; Close(); return false; }

        // Disc struct.
        uint8_t dbuf[0xDC];
        if (!RawFileRead(0x48, dbuf, 0xDC)) { Close(); return false; }
        dDiscType = ReadBE32(dbuf);
        dCompression = ReadBE32(dbuf + 4);
        dComprLevel = ReadBE32(dbuf + 8);
        dChunkSize = ReadBE32(dbuf + 12);
        std::memcpy(dHeader, dbuf + 0x10, 0x80);
        dNumPart = ReadBE32(dbuf + 0x90);
        dPartSize = ReadBE32(dbuf + 0x94);
        dPartOff = ReadBE64(dbuf + 0x98);
        std::memcpy(dPartHash, dbuf + 0xA0, 20);
        dNumRawData = ReadBE32(dbuf + 0xB4);
        dRawDataOff = ReadBE64(dbuf + 0xB8);
        dRawDataSize = ReadBE32(dbuf + 0xC0);
        dNumGroup = ReadBE32(dbuf + 0xC4);
        dGroupOff = ReadBE64(dbuf + 0xC8);
        dGroupSize = ReadBE32(dbuf + 0xD0);
        dComprDataLen = dbuf[0xD4];
        std::memcpy(dComprData, dbuf + 0xD5, 7);

        if (dDiscType != 2) { std::cerr << "[RVZ] Non un disco Wii\n"; Close(); return false; }
        if (dCompression != 0) { std::cerr << "[RVZ] Compressione non-None non supportata\n"; Close(); return false; }
        if (dChunkSize < SECTOR_SIZE || (dChunkSize % SECTOR_SIZE) != 0) {
            std::cerr << "[RVZ] Chunk size non valido\n"; Close(); return false;
        }
        if (dPartSize < 48) { std::cerr << "[RVZ] Partition entry size non valido\n"; Close(); return false; }

        // Tabella partizioni (tutti i campi big-endian).
        {
            std::vector<uint8_t> partsRaw((size_t)dNumPart * dPartSize);
            if (!RawFileRead(dPartOff, partsRaw.data(), (uint32_t)partsRaw.size())) { Close(); return false; }
            parts.resize(dNumPart);
            for (size_t pi = 0; pi < dNumPart; ++pi) {
                const uint8_t* e = partsRaw.data() + pi * dPartSize;
                std::memcpy(parts[pi].key, e, 16);
                for (int s = 0; s < 2; ++s) {
                    const uint8_t* d = e + 16 + (size_t)s * 16;
                    parts[pi].data[s].firstSector = ReadBE32(d);
                    parts[pi].data[s].numSector = ReadBE32(d + 4);
                    parts[pi].data[s].groupIndex = ReadBE32(d + 8);
                    parts[pi].data[s].numGroup = ReadBE32(d + 12);
                }
            }
        }

        // Titolo dall'header del disco (dHeader e' i primi 0x80 byte del disco).
        gameId.assign(reinterpret_cast<const char*>(dHeader), 6);
        const char* tp = reinterpret_cast<const char*>(dHeader + 0x20);
        gameTitle.assign(tp, strnlen(tp, 64));
        isWiiDisc = true;

        // Raw table (tutti i campi big-endian). Offset allineato al settore
        // verso il basso e dimensione aumentata di conseguenza (come Dolphin).
        {
            std::vector<uint8_t> rawsRaw((size_t)dNumRawData * 24);
            if (!RawFileRead(dRawDataOff, rawsRaw.data(), (uint32_t)rawsRaw.size())) { Close(); return false; }
            raws.resize(dNumRawData);
            for (uint32_t i = 0; i < dNumRawData; ++i) {
                const uint8_t* e = rawsRaw.data() + (size_t)i * 24;
                uint64_t off = ReadBE64(e);
                uint64_t sz = ReadBE64(e + 8);
                const uint64_t alignedOff = off & ~(SECTOR_SIZE - 1);
                sz += off - alignedOff;
                raws[i].rawDataOff = alignedOff;
                raws[i].rawDataSize = sz;
                raws[i].groupIndex = ReadBE32(e + 16);
                raws[i].numGroup = ReadBE32(e + 20);
            }
        }

        // Group table (tutti i campi big-endian).
        {
            std::vector<uint8_t> groupsRaw((size_t)dNumGroup * 12);
            if (!RawFileRead(dGroupOff, groupsRaw.data(), (uint32_t)groupsRaw.size())) { Close(); return false; }
            groups.resize(dNumGroup);
            for (uint32_t i = 0; i < dNumGroup; ++i) {
                const uint8_t* e = groupsRaw.data() + (size_t)i * 12;
                groups[i].offset = ReadBE32(e);
                groups[i].size = ReadBE32(e + 4);
                groups[i].packedSize = ReadBE32(e + 8);
            }
        }

        // I dati delle partizioni in RVZ sono gia' decifrati e senza hash.
        isPartitionEncrypted = false;
        isOpen = true;
        std::cerr << "[RVZ] Disco " << gameId << " '" << gameTitle << "' chunk="
                  << dChunkSize << " parti=" << dNumPart << " gruppi=" << dNumGroup << "\n";
        return true;
    }

    // Legge byte dallo spazio dati della partizione scelta (offset relativi a
    // boot.bin, settori da 0x7C00 byte senza aree hash).
    bool ReadPartition(uint64_t relOffset, void* dst, uint32_t size) const {
        return ReadPartitionData(relOffset, dst, size);
    }

    // Cerca un header DOL valido scansionando i dati della partizione a blocchi.
    bool FindDolHeader(uint64_t& outRelOffset, uint32_t& outMaxEnd) const {
        const uint32_t blockSize = 0x20000;
        const uint64_t scanLimit = 64ull * 1024 * 1024;
        // Estensione dati della partizione (per non leggere oltre).
        uint64_t partExtent = 0;
        if (partitionIndex < parts.size()) {
            const PartEntry& p = parts[partitionIndex];
            for (int s = 0; s < 2; ++s) {
                if (!p.data[s].numSector) continue;
                uint64_t off = (uint64_t)(p.data[s].firstSector - p.data[0].firstSector) * DATA_SIZE;
                uint64_t end = off + (uint64_t)p.data[s].numSector * DATA_SIZE;
                if (end > partExtent) partExtent = end;
            }
        }
        const uint64_t limit = std::min<uint64_t>(scanLimit, partExtent ? partExtent : scanLimit);
        std::vector<uint8_t> buf(blockSize);
        for (uint64_t relOff = 0; relOff + 0xE4 <= limit; relOff += blockSize) {
            uint32_t toRead = (uint32_t)std::min<uint64_t>(blockSize, limit - relOff);
            if (!ReadPartitionData(relOff, buf.data(), toRead)) return false;
            for (uint32_t o = 0; o + 0xE4 <= toRead; o += 4) {
                if (ReadBE32(buf.data() + o) != 0x100u) continue;
                uint32_t maxEnd = 0;
                if (!ValidateDolHeader(buf.data() + o, maxEnd)) continue;
                if (relOff + o + maxEnd > limit) continue; // header trovato ma DOL incompleto
                outRelOffset = relOff + o;
                outMaxEnd = maxEnd;
                return true;
            }
        }
        return false;
    }

    bool ExtractMainDol(std::vector<uint8_t>& outDol) const {
        if (!isOpen) return false;
        // 1) Prova l'offset indicato da boot+bi2.
        if (dolOffsetInPart != 0) {
            if (ExtractAt(dolOffsetInPart, outDol)) {
                std::cerr << "[RVZ] DOL estratto da dolOffsetInPart=0x" << std::hex
                          << dolOffsetInPart << std::dec << ": " << outDol.size()
                          << " byte, entry=0x" << std::hex << ReadBE32(outDol.data() + 0xE0)
                          << std::dec << "\n";
                return true;
            }
        }
        // 2) Fallback: scansione a blocchi della partizione.
        uint64_t relOff = 0;
        uint32_t maxEnd = 0;
        if (!FindDolHeader(relOff, maxEnd)) {
            std::cerr << "[RVZ] Nessun header DOL valido nella partizione\n";
            return false;
        }
        outDol.assign(maxEnd, 0);
        if (!ReadPartitionData(relOff, outDol.data(), maxEnd)) return false;
        std::cerr << "[RVZ] DOL trovato per scansione a 0x" << std::hex << relOff << std::dec
                  << ": " << outDol.size() << " byte, entry=0x" << std::hex
                  << ReadBE32(outDol.data() + 0xE0) << std::dec << "\n";
        return true;
    }

    // Identifica la partizione di gioco (boot+bi2 valido e dimensione
    // maggiore), ne estrae DOL/FST e i primi 0x2440 byte (boot.bin + bi2.bin).
    bool PrepareBoot() {
        if (!isOpen) return false;
        int bestPi = -1;
        uint64_t bestSectors = 0;
        std::vector<uint8_t> bestBoot;
        for (size_t pi = 0; pi < parts.size(); ++pi) {
            if (parts[pi].data[0].numSector == 0) continue;
            int bootSeg = -1;
            std::vector<uint8_t> bb(0x2440);
            for (int s = 0; s < 2 && bootSeg < 0; ++s) {
                // Il boot+bi2 sta all'inizio dei dati del primo segmento.
                if (parts[pi].data[s].numSector == 0) continue;
                if (s != 0) continue;
                if (!ReadSegmentRange(parts[pi], s, 0, bb.data(), (uint32_t)bb.size())) continue;
                if (ReadBE32(bb.data() + 0x18) == 0x5D1C9EA3u) bootSeg = s;
            }
            if (bootSeg < 0) continue;
            uint64_t total = 0;
            for (int s = 0; s < 2; ++s) total += (uint64_t)parts[pi].data[s].numSector;
            if (total > bestSectors) {
                bestSectors = total;
                bestPi = (int)pi;
                bestBoot = std::move(bb);
            }
        }
        if (bestPi < 0) {
            std::cerr << "[RVZ] Nessuna partizione con boot+bi2 valido\n";
            return false;
        }
        partitionIndex = (uint32_t)bestPi;
        bootAndBi2 = std::move(bestBoot);
        partDataDiscOffset = (uint64_t)parts[partitionIndex].data[0].firstSector * SECTOR_SIZE;
        dolOffsetInPart = (uint64_t)ReadBE32(bootAndBi2.data() + 0x420) << 2;
        fstOffsetInPart = (uint64_t)ReadBE32(bootAndBi2.data() + 0x424) << 2;
        fstSize = (uint64_t)ReadBE32(bootAndBi2.data() + 0x428) << 2;
        std::cerr << "[RVZ] Partizione gioco=" << partitionIndex << " DOL @ 0x" << std::hex
                  << dolOffsetInPart << " FST @ 0x" << fstOffsetInPart << " sz 0x" << fstSize
                  << std::dec << "\n";
        if (fstOffsetInPart && fstSize && fstSize <= 16ull * 1024 * 1024) {
            fstData.resize((size_t)fstSize);
            if (!ReadPartitionData(fstOffsetInPart, fstData.data(), (uint32_t)fstSize))
                fstData.clear();
        }
        return true;
    }
};

} // namespace WiiPort
