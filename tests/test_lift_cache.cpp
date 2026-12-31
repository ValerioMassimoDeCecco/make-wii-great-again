// Test della cache persistente delle istruzioni (issue #18):
//  - prima lift senza cache: corpo e diagnostica di riferimento;
//  - prima run con cache: tutte miss, nessun hit;
//  - seconda run sullo stesso DOL: tutte hit, corpo e diagnostica identici;
//  - DOL modificato: il fingerprint globale cambia e le istruzioni missano;
//  - file di cache corrotto: la cache si ripara senza fallire il lifting.
#include "ppc_lifter.hpp"
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

using namespace WiiPort;
namespace fs = std::filesystem;

static int failures = 0;

static void Check(bool cond, const char* what) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

static bool MakeDol(DolExecutable& dol, const std::vector<uint32_t>& words,
                    uint32_t base = 0x80004000) {
    dol = DolExecutable{};
    dol.entryPoint = base;
    DolSection sec{};
    sec.offset = 0x100;
    sec.address = base;
    sec.size = static_cast<uint32_t>(words.size() * 4);
    sec.isText = true;
    sec.data.resize(sec.size);
    for (size_t i = 0; i < words.size(); ++i) {
        sec.data[i * 4 + 0] = static_cast<uint8_t>(words[i] >> 24);
        sec.data[i * 4 + 1] = static_cast<uint8_t>(words[i] >> 16);
        sec.data[i * 4 + 2] = static_cast<uint8_t>(words[i] >> 8);
        sec.data[i * 4 + 3] = static_cast<uint8_t>(words[i]);
    }
    dol.sections.push_back(sec);
    return true;
}

using Bodies = std::vector<std::pair<uint32_t, std::string>>;

static Bodies LiftAll(PPCLifter& lifter) {
    Bodies bodies;
    for (uint32_t addr : lifter.discoveredFunctions) {
        bodies.emplace_back(addr, lifter.LiftFunction(addr));
    }
    return bodies;
}

static bool SameBodies(const Bodies& a, const Bodies& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].first != b[i].first || a[i].second != b[i].second) return false;
    }
    return true;
}

static bool SameDiagnostics(const LifterDiagnostics& a, const LifterDiagnostics& b) {
    return a.instructions == b.instructions &&
           a.nopPadding == b.nopPadding &&
           a.nopOri == b.nopOri &&
           a.isync == b.isync &&
           a.syncCacheTlbNoops == b.syncCacheTlbNoops &&
           a.unsupportedTotal == b.unsupportedTotal &&
           a.unsupported == b.unsupported;
}

static fs::path CacheDir() {
    fs::path dir = fs::temp_directory_path() / "mwga_lift_cache_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

int main() {
    // Prologo A, chiamata a B, ritorno; B con nop/isync e una coda.
    const std::vector<uint32_t> words = {
        0x9421FFF0, // 0x80004000 stwu r1,-16(r1)
        0x3860002A, // 0x80004004 li r3,42
        0x48000009, // 0x80004008 bl 0x80004010
        0x4E800020, // 0x8000400C blr
        0x9421FFF0, // 0x80004010 stwu r1,-16(r1)
        0x60000000, // 0x80004014 nop
        0x4C00012C, // 0x80004018 isync
        0x4E800020, // 0x8000401C blr
        0x4E800020, // 0x80004020 blr (coda di B)
    };

    DolExecutable dol;
    MakeDol(dol, words);

    // --- Run di riferimento senza cache ----------------------------------
    LifterDiagnostics refDiag;
    Bodies refBodies;
    {
        PPCLifter lifter(dol);
        lifter.DiscoverAllFunctions();
        refBodies = LiftAll(lifter);
        refDiag = lifter.diagnostics;
    }
    Check(!refBodies.empty(), "reference: almeno una funzione liftata");
    Check(refDiag.instructions == words.size(), "reference: tutte le parole sono istruzioni");

    const fs::path dir = CacheDir();

    // --- Prima run con cache: tutto miss ---------------------------------
    {
        PPCLifter lifter(dol);
        lifter.DiscoverAllFunctions();
        Check(lifter.EnableInstructionCache(dir), "enable cache run 1");
        Bodies bodies = LiftAll(lifter);
        lifter.FlushInstructionCache();
        const LiftCacheStats* st = lifter.InstructionCacheStats();
        Check(SameBodies(bodies, refBodies), "run 1: corpi identici al riferimento");
        Check(SameDiagnostics(lifter.diagnostics, refDiag), "run 1: diagnostica identica");
        Check(st != nullptr && st->hits == 0, "run 1: zero hit");
        Check(st != nullptr && st->misses == refDiag.instructions, "run 1: miss = istruzioni");
        Check(st != nullptr && st->loadedEntries == 0, "run 1: nessuna entry preesistente");
    }

    // Il journal deve esistere ed essere non vuoto.
    bool journalFound = false;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().extension() == ".lc" && e.file_size() > 40) journalFound = true;
    }
    Check(journalFound, "journal cache creato e popolato");

    // --- Seconda run: tutto hit, stessi output ----------------------------
    {
        PPCLifter lifter(dol);
        lifter.DiscoverAllFunctions();
        Check(lifter.EnableInstructionCache(dir), "enable cache run 2");
        Bodies bodies = LiftAll(lifter);
        lifter.FlushInstructionCache();
        const LiftCacheStats* st = lifter.InstructionCacheStats();
        Check(SameBodies(bodies, refBodies), "run 2: corpi identici al riferimento");
        Check(SameDiagnostics(lifter.diagnostics, refDiag), "run 2: diagnostica ricostruita");
        Check(st != nullptr && st->misses == 0, "run 2: zero miss");
        Check(st != nullptr && st->hits == refDiag.instructions, "run 2: hit = istruzioni");
    }

    // --- DOL modificato: contesto diverso, nessun hit ---------------------
    {
        DolExecutable dol2 = dol;
        // Cambia il nop a 0x80004014 in li r4,5 (parola all'offset 0x14).
        dol2.sections[0].data[0x14 + 0] = 0x38;
        dol2.sections[0].data[0x14 + 1] = 0x80;
        dol2.sections[0].data[0x14 + 2] = 0x00;
        dol2.sections[0].data[0x14 + 3] = 0x05;

        PPCLifter lifter(dol2);
        lifter.DiscoverAllFunctions();
        Check(lifter.EnableInstructionCache(dir), "enable cache run 3 (DOL modificato)");
        Bodies bodies = LiftAll(lifter);
        lifter.FlushInstructionCache();
        const LiftCacheStats* st = lifter.InstructionCacheStats();
        Check(st != nullptr && st->hits == 0, "run 3: DOL diverso -> zero hit");
        Check(st != nullptr && st->misses > 0, "run 3: DOL diverso -> miss");
        bool changed = false;
        for (size_t i = 0; i < bodies.size() && i < refBodies.size(); ++i) {
            if (bodies[i].first == refBodies[i].first &&
                bodies[i].second != refBodies[i].second) {
                changed = true;
            }
        }
        Check(changed, "run 3: il corpo della funzione modificata cambia");
    }

    // --- Journal corrotto: la cache si resetta e il lifting funziona ------
    {
        for (const auto& e : fs::directory_iterator(dir)) {
            if (e.path().extension() == ".lc") {
                std::ofstream junk(e.path(), std::ios::binary | std::ios::trunc);
                junk << "NON-UN-MAGIC-VALIDO-PER-NIENTE";
            }
        }
        PPCLifter lifter(dol);
        lifter.DiscoverAllFunctions();
        Check(lifter.EnableInstructionCache(dir), "enable cache run 4 (journal corrotto)");
        Bodies bodies = LiftAll(lifter);
        lifter.FlushInstructionCache();
        const LiftCacheStats* st = lifter.InstructionCacheStats();
        Check(SameBodies(bodies, refBodies), "run 4: corpi corretti dopo corruzione");
        Check(st != nullptr && st->hits == 0 && st->misses == refDiag.instructions,
              "run 4: cache resettata, tutte miss");
    }

    // --- Dopo la riparazione, una run successiva hittta di nuovo ----------
    {
        PPCLifter lifter(dol);
        lifter.DiscoverAllFunctions();
        Check(lifter.EnableInstructionCache(dir), "enable cache run 5");
        Bodies bodies = LiftAll(lifter);
        const LiftCacheStats* st = lifter.InstructionCacheStats();
        Check(SameBodies(bodies, refBodies), "run 5: corpi identici");
        Check(st != nullptr && st->hits == refDiag.instructions && st->misses == 0,
              "run 5: nuovo journal -> tutte hit");
    }

    std::error_code ec;
    fs::remove_all(dir, ec);

    if (failures != 0) {
        std::fprintf(stderr, "%d lift-cache check(s) failed\n", failures);
        return 1;
    }
    std::printf("ALL LIFT CACHE TESTS PASSED\n");
    return 0;
}
