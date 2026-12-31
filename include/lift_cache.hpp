#pragma once

// Cache persistente della traduzione PowerPC -> C++ del lifter.
// Una entry per ogni istruzione: la chiave copre il contenuto del DOL,
// l'analisi (funzioni/scoperte, simboli, setjmp/longjmp, chiamanti RFI) e
// pc + parola dell'istruzione. Un hit restituisce quindi il codice generato
// per quello stesso identico contesto; contesti diversi producono file di
// cache diversi (<globalHash>.lc nella directory .liftcache accanto all'output).
//
// Il file e' un journal length-prefixed: le entry nuove vengono aggiunte in
// coda senza riscrivere tutto; un record finale troncato (crash a meta'
// scrittura) viene rilevato e il file viene troncato all'ultimo record valido.

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
  #include <bcrypt.h>
#else
  #include <openssl/evp.h>
#endif

namespace WiiPort {

inline bool LiftCacheSha256(const void* data, size_t len, unsigned char out[32]) {
#if defined(_WIN32)
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0;
    if (ok) ok = BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0;
    if (ok && len > 0) {
        ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<void*>(data)),
                            static_cast<ULONG>(len), 0) == 0;
    }
    if (ok) ok = BCryptFinishHash(hash, out, 32, 0) == 0;
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
#else
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) return false;
    bool ok = EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 &&
              EVP_DigestUpdate(ctx, data, len) == 1;
    unsigned int digestLen = 32;
    if (ok) ok = EVP_DigestFinal_ex(ctx, out, &digestLen) == 1 && digestLen == 32;
    EVP_MD_CTX_free(ctx);
    return ok;
#endif
}

inline std::string LiftCacheToHex(const unsigned char digest[32]) {
    static const char* kHex = "0123456789abcdef";
    std::string s(64, '0');
    for (int i = 0; i < 32; ++i) {
        s[i * 2] = kHex[digest[i] >> 4];
        s[i * 2 + 1] = kHex[digest[i] & 15];
    }
    return s;
}

// Delta dei contatori diagnostici prodotto da una singola LiftInstruction.
// In caso di hit la diagnostica globale viene ricostruita applicando il delta.
struct LiftDiagDelta {
    uint64_t instructions = 0;
    uint64_t nopPadding = 0;
    uint64_t nopOri = 0;
    uint64_t isync = 0;
    uint64_t syncCacheTlb = 0;
    uint64_t unsupportedTotal = 0;
    std::vector<std::pair<std::string, uint64_t>> unsupported;
};

struct LiftCacheStats {
    uint64_t loadedEntries = 0;
    uint64_t hits = 0;
    uint64_t misses = 0;
    uint64_t hitBytes = 0;
    uint64_t missBytes = 0;
    bool fileOk = false;
};

class InstructionLiftCache {
public:
    using Key = std::array<unsigned char, 32>;

    InstructionLiftCache() = default;
    ~InstructionLiftCache() { Close(); }

    InstructionLiftCache(const InstructionLiftCache&) = delete;
    InstructionLiftCache& operator=(const InstructionLiftCache&) = delete;

    // Apre (o crea) il journal <dir>/<keyHex>.lc e ne carica le entry.
    // Restituisce false solo se la directory o il file non sono utilizzabili.
    bool Open(const std::filesystem::path& dir, const std::string& keyHex) {
        Close();
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) return false;
        path_ = dir / (keyHex + ".lc");

        uintmax_t fileSize = 0;
        if (std::filesystem::exists(path_, ec)) {
            fileSize = std::filesystem::file_size(path_, ec);
        }

        uint64_t goodEnd = 0;
        bool magicOk = false;
        {
            std::ifstream in(path_, std::ios::binary);
            if (in) {
                char magic[8] = {};
                if (in.read(magic, 8) && std::memcmp(magic, kMagic, 8) == 0) {
                    magicOk = true;
                    goodEnd = 8;
                    while (true) {
                        Key key{};
                        std::string stmt;
                        LiftDiagDelta diag;
                        if (!ReadRecord(in, key, stmt, diag)) break;
                        Entry entry;
                        entry.stmt = std::move(stmt);
                        entry.diag = std::move(diag);
                        map_[key] = std::move(entry);
                        goodEnd = static_cast<uint64_t>(in.tellg());
                    }
                }
            }
        }

        if (!magicOk) {
            // File di versione sconosciuta o senza magic: ricomincia da zero.
            map_.clear();
            std::filesystem::remove(path_, ec);
            goodEnd = 0;
        } else if (goodEnd < fileSize) {
            // Record finale troncato: rimuovi i byte residui prima di appendere.
            std::filesystem::resize_file(path_, goodEnd, ec);
        }

        stats_ = LiftCacheStats{};
        stats_.loadedEntries = map_.size();
        stats_.fileOk = true;

        out_.open(path_, std::ios::binary | std::ios::app);
        if (!out_) {
            stats_.fileOk = false;
            return false;
        }
        if (goodEnd == 0) {
            out_.write(kMagic, 8);
            out_.flush();
        }
        return true;
    }

    // Cerca e rimuove la entry (move-out: il testo passa direttamente al
    // chiamante, evitando di duplicare in RAM l'intero codice generato).
    bool Lookup(const Key& key, std::string& stmt, LiftDiagDelta& diag) {
        auto it = map_.find(key);
        if (it == map_.end()) return false;
        stmt = std::move(it->second.stmt);
        diag = std::move(it->second.diag);
        stats_.hits++;
        stats_.hitBytes += stmt.size();
        map_.erase(it);
        return true;
    }

    // Persiste una entry nuova. Le entry della run corrente non vengono
    // reinserite nella mappa: ogni istruzione viene liftata una sola volta.
    void Store(const Key& key, const std::string& stmt, const LiftDiagDelta& diag) {
        stats_.misses++;
        stats_.missBytes += stmt.size();
        if (!out_.is_open()) return;
        WriteRecord(out_, key, stmt, diag);
    }

    void Flush() {
        if (out_.is_open()) out_.flush();
    }

    void Close() {
        if (out_.is_open()) {
            out_.flush();
            out_.close();
        }
        map_.clear();
    }

    const LiftCacheStats& Stats() const { return stats_; }

private:
    struct Entry {
        std::string stmt;
        LiftDiagDelta diag;
    };

    struct KeyHash {
        size_t operator()(const Key& k) const noexcept {
            size_t h = 0;
            std::memcpy(&h, k.data(), sizeof(h));
            return h;
        }
    };

    static constexpr char kMagic[8] = {'M', 'W', 'G', 'A', 'L', 'C', '0', '1'};
    static constexpr uint32_t kMaxStmtBytes = 16u * 1024u * 1024u;
    static constexpr uint32_t kMaxUnsupportedLabels = 100000;
    static constexpr uint32_t kMaxLabelBytes = 100000;

    static void WriteU32(std::ostream& o, uint32_t v) {
        char b[4] = {char(v & 0xFF), char((v >> 8) & 0xFF),
                     char((v >> 16) & 0xFF), char((v >> 24) & 0xFF)};
        o.write(b, 4);
    }

    static void WriteU64(std::ostream& o, uint64_t v) {
        char b[8];
        for (int i = 0; i < 8; ++i) b[i] = char((v >> (8 * i)) & 0xFF);
        o.write(b, 8);
    }

    static bool ReadU32(std::istream& i, uint32_t& v) {
        unsigned char b[4];
        if (!i.read(reinterpret_cast<char*>(b), 4)) return false;
        v = uint32_t(b[0]) | (uint32_t(b[1]) << 8) |
            (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
        return true;
    }

    static bool ReadU64(std::istream& i, uint64_t& v) {
        unsigned char b[8];
        if (!i.read(reinterpret_cast<char*>(b), 8)) return false;
        v = 0;
        for (int k = 0; k < 8; ++k) v |= uint64_t(b[k]) << (8 * k);
        return true;
    }

    static void WriteRecord(std::ostream& o, const Key& key, const std::string& stmt,
                            const LiftDiagDelta& d) {
        o.write(reinterpret_cast<const char*>(key.data()), 32);
        WriteU32(o, static_cast<uint32_t>(stmt.size()));
        o.write(stmt.data(), static_cast<std::streamsize>(stmt.size()));
        WriteU64(o, d.instructions);
        WriteU64(o, d.nopPadding);
        WriteU64(o, d.nopOri);
        WriteU64(o, d.isync);
        WriteU64(o, d.syncCacheTlb);
        WriteU64(o, d.unsupportedTotal);
        WriteU32(o, static_cast<uint32_t>(d.unsupported.size()));
        for (const auto& [label, count] : d.unsupported) {
            WriteU32(o, static_cast<uint32_t>(label.size()));
            o.write(label.data(), static_cast<std::streamsize>(label.size()));
            WriteU64(o, count);
        }
    }

    static bool ReadRecord(std::istream& i, Key& key, std::string& stmt,
                           LiftDiagDelta& d) {
        if (!i.read(reinterpret_cast<char*>(key.data()), 32)) return false;
        uint32_t len = 0;
        if (!ReadU32(i, len) || len > kMaxStmtBytes) return false;
        stmt.resize(len);
        if (len > 0 && !i.read(stmt.data(), len)) return false;
        if (!ReadU64(i, d.instructions) || !ReadU64(i, d.nopPadding) ||
            !ReadU64(i, d.nopOri) || !ReadU64(i, d.isync) ||
            !ReadU64(i, d.syncCacheTlb) || !ReadU64(i, d.unsupportedTotal)) {
            return false;
        }
        uint32_t labelCount = 0;
        if (!ReadU32(i, labelCount) || labelCount > kMaxUnsupportedLabels) return false;
        d.unsupported.clear();
        d.unsupported.reserve(labelCount);
        for (uint32_t n = 0; n < labelCount; ++n) {
            uint32_t labelLen = 0;
            if (!ReadU32(i, labelLen) || labelLen > kMaxLabelBytes) return false;
            std::string label(labelLen, '\0');
            if (labelLen > 0 && !i.read(label.data(), labelLen)) return false;
            uint64_t count = 0;
            if (!ReadU64(i, count)) return false;
            d.unsupported.emplace_back(std::move(label), count);
        }
        return true;
    }

    std::filesystem::path path_;
    std::ofstream out_;
    std::unordered_map<Key, Entry, KeyHash> map_;
    LiftCacheStats stats_;
};

} // namespace WiiPort
