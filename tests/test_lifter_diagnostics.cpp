// Unit test for PPCLifter diagnostics: unsupported instructions and no-op
// classes must be counted explicitly instead of vanishing into comments.
#include "ppc_lifter.hpp"
#include <cstdio>
#include <string>
#include <vector>

using namespace WiiPort;

static bool MakeDol(DolExecutable& dol, const std::vector<uint32_t>& words, uint32_t base = 0x80004000) {
    dol = DolExecutable{};
    dol.entryPoint = base;
    DolSection sec{};
    sec.offset = 0x100;
    sec.address = base;
    sec.size = (uint32_t)(words.size() * 4);
    sec.isText = true;
    sec.data.resize(sec.size);
    for (size_t i = 0; i < words.size(); ++i) {
        sec.data[i * 4 + 0] = (uint8_t)(words[i] >> 24);
        sec.data[i * 4 + 1] = (uint8_t)(words[i] >> 16);
        sec.data[i * 4 + 2] = (uint8_t)(words[i] >> 8);
        sec.data[i * 4 + 3] = (uint8_t)(words[i]);
    }
    dol.sections.push_back(sec);
    return true;
}

static int failures = 0;

static void Check(bool cond, const char* what) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

int main() {
    {
        const std::vector<uint32_t> words = {
            0x00000000, // op0: nop / padding
            0x60000000, // op24: ori nop
            0x4C00012C, // op19 xo150: isync
            0x7C0004AC, // op31 xo598: sync/cache/tlb nop
            0x10000004, // op4 xo10=2 (xo5=2): non supportata
            0x4C0007CE, // op19 xo999: non supportata
            0x7C000006, // op31 xo3: non supportata
            0x04000000, // opcode 1: non supportato
            0x4E800020, // blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        const LifterDiagnostics& d = lifter.diagnostics;

        Check(d.instructions == words.size(), "instructions counter");
        Check(d.nopPadding == 1, "nop/padding counter");
        Check(d.nopOri == 1, "nop/ori counter");
        Check(d.isync == 1, "isync counter");
        Check(d.syncCacheTlbNoops == 1, "sync/cache/tlb nop counter");
        Check(d.unsupportedTotal == 0, "invalid encodings are not unsupported");
        Check(d.unsupported.empty(), "unsupported labels empty");
        Check(body.find("/* Op4 XO") == std::string::npos, "no Op4 comment emitted");
        Check(body.find("/* Op19 XO") == std::string::npos, "no Op19 comment emitted");
        Check(body.find("/* Op31 XO") == std::string::npos, "no Op31 comment emitted");
        Check(body.find("/* Opcode: 1 */") == std::string::npos, "no Opcode comment emitted");
        Check(body.find("PPC_ProgramException(ctx, PPC_PROGRAM_ILLEGAL, 0x80004010)") != std::string::npos, "Op4 invalid -> ILLEGAL");
        Check(body.find("PPC_ProgramException(ctx, PPC_PROGRAM_ILLEGAL, 0x80004014)") != std::string::npos, "Op19 invalid -> ILLEGAL");
        Check(body.find("PPC_ProgramException(ctx, PPC_PROGRAM_ILLEGAL, 0x80004018)") != std::string::npos, "Op31 invalid -> ILLEGAL");
        Check(body.find("PPC_ProgramException(ctx, PPC_PROGRAM_ILLEGAL, 0x8000401C)") != std::string::npos, "Opcode 1 invalid -> ILLEGAL");
        Check(body.find("/* nop / padding */;") != std::string::npos, "nop/padding comment emitted");
        Check(body.find("/* isync */;") != std::string::npos, "isync comment emitted");
        Check(body.find("/* sync/cache/tlb nop */;") != std::string::npos, "sync/cache/tlb comment emitted");
    }
    {
        // Una funzione pulita non deve riportare falsi positivi.
        const std::vector<uint32_t> words = {
            0x3860002A, // li r3, 42
            0x4E800020, // blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        lifter.LiftFunction(dol.entryPoint);
        const LifterDiagnostics& d = lifter.diagnostics;
        Check(d.instructions == 2, "clean instructions counter");
        Check(d.unsupportedTotal == 0, "clean unsupported total");
        Check(d.unsupported.empty(), "clean unsupported map");
        Check(d.nopPadding == 0 && d.nopOri == 0 && d.isync == 0 && d.syncCacheTlbNoops == 0,
              "clean no-op counters");
    }
    {
        // Una funzione che finisce con bl (ritorno a pc+4) seguita da una funzione scoperta
        // non deve essere troncata: il flusso cade nella funzione successiva.
        const std::vector<uint32_t> words = {
            0x3860002A, // 0x80004000: li r3, 42
            0x48000005, // 0x80004004: bl 0x80004008 (ultima istruzione di A)
            0x9421FFF0, // 0x80004008: stwu r1, -16(r1) (prologo di B, funzione scoperta)
            0x38600007, // 0x8000400C: li r3, 7
            0x4E800020, // 0x80004010: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        lifter.DiscoverAllFunctions();
        Check(lifter.discoveredFunctions.count(0x80004000) == 1, "trailing bl: A scoperta");
        Check(lifter.discoveredFunctions.count(0x80004008) == 1, "trailing bl: B scoperta");
        std::string body = lifter.LiftFunction(0x80004000);
        Check(body.find("Func_0x80004008(ctx); return;") != std::string::npos,
              "trailing bl: fallthrough verso B emesso");
        Check(body.find("ShouldUnwindRfi") == std::string::npos,
              "trailing bl: nessun unwind RFI spurio");
    }
    {
        // Le funzioni con rfi senza mflr e i loro chiamanti (fino a profondita' 3)
        // devono emettere ShouldUnwindRfi dopo chiamate/mtmsr/rfi.
        const std::vector<uint32_t> words = {
            0x48000009, // 0x80004000: bl 0x80004008 (chiamante della funzione RFI)
            0x4E800020, // 0x80004004: blr
            0x4C000064, // 0x80004008: rfi (senza mflr)
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        lifter.DiscoverAllFunctions();
        Check(lifter.rfiCallers.count(0x80004008) == 1, "rfi: funzione RFI in rfiCallers");
        Check(lifter.rfiCallers.count(0x80004000) == 1, "rfi: chiamante in rfiCallers");
        std::string caller = lifter.LiftFunction(0x80004000);
        Check(caller.find("Func_0x80004008(ctx); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "rfi: chiamante emette ShouldUnwindRfi dopo bl");
        std::string rfiFn = lifter.LiftFunction(0x80004008);
        Check(rfiFn.find("PPC_HandleRfi(ctx, 0x80004008); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "rfi: funzione RFI emette PC + ShouldUnwindRfi dopo rfi");
    }
    {
        // Trap con consegna program exception: PC dell'istruzione passato a PPC_Trap.
        const std::vector<uint32_t> words = {
            0x0C830007, // 0x80004000: twi 4, r3, 7
            0x7C832008, // 0x80004004: tw 4, r3, r4
            0x4E800020, // 0x80004008: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(body.find("if (PPC_Trap(ctx, 4, (int32_t)ctx->r[3], 7, 0x80004000)) return;") != std::string::npos,
              "twi: PPC_Trap con PC istruzione");
        Check(body.find("if (PPC_Trap(ctx, 4, (int32_t)ctx->r[3], (int32_t)ctx->r[4], 0x80004004)) return;") != std::string::npos,
              "tw: PPC_Trap con PC istruzione");
    }
    {
        // SPR: fast path 1/8/9 senza unwind check; slow/invalid con PC + ShouldUnwindRfi; mftb 268/269 senza check.
        const std::vector<uint32_t> words = {
            0x7C6802A6, // 0x80004000: mflr r3 (mfspr 8)
            0x7C8902A6, // 0x80004004: mfctr r4 (mfspr 9)
            0x7CA102A6, // 0x80004008: mfxer r5 (mfspr 1)
            0x7CD202A6, // 0x8000400C: mfdsisr r6 (mfspr 18)
            0x7CEC42A6, // 0x80004010: mfspr r7,268
            0x7D0C42E6, // 0x80004014: mftb r8,268
            0x7D2D42E6, // 0x80004018: mftbu r9,269
            0x7D4C4AE6, // 0x8000401C: mftb r10,300
            0x7C8803A6, // 0x80004020: mtlr r4 (mtspr 8)
            0x7CA903A6, // 0x80004024: mtctr r5 (mtspr 9)
            0x7CC103A6, // 0x80004028: mtxer r6 (mtspr 1)
            0x7CFB03A6, // 0x8000402C: mtspr 27,r7
            0x7D1F43A6, // 0x80004030: mtspr 287,r8
            0x4E800020, // 0x80004034: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "spr: nessuna non supportata");
        Check(body.find("ctx->r[3] = PPC_GetSPR(ctx, 8);") != std::string::npos, "mflr: fast path");
        Check(body.find("ctx->r[4] = PPC_GetSPR(ctx, 9);") != std::string::npos, "mfctr: fast path");
        Check(body.find("ctx->r[5] = PPC_GetSPR(ctx, 1);") != std::string::npos, "mfxer: fast path");
        Check(body.find("ctx->r[6] = PPC_GetSPR(ctx, 18, 0x8000400C); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "mfdsisr: slow + PC + unwind");
        Check(body.find("ctx->r[7] = PPC_GetSPR(ctx, 268, 0x80004010); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "mfspr 268: slow + PC + unwind");
        Check(body.find("ctx->r[8] = PPC_GetTBR(ctx, 268);") != std::string::npos, "mftb 268: senza check");
        Check(body.find("ctx->r[9] = PPC_GetTBR(ctx, 269);") != std::string::npos, "mftbu 269: senza check");
        Check(body.find("ctx->r[10] = PPC_GetTBR(ctx, 300, 0x8000401C); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "mftb 300: ILLEGAL + PC + unwind");
        Check(body.find("PPC_SetSPR(ctx, 8, ctx->r[4]);") != std::string::npos, "mtlr: fast path");
        Check(body.find("PPC_SetSPR(ctx, 9, ctx->r[5]);") != std::string::npos, "mtctr: fast path");
        Check(body.find("PPC_SetSPR(ctx, 1, ctx->r[6]);") != std::string::npos, "mtxer: fast path");
        Check(body.find("PPC_SetSPR(ctx, 27, ctx->r[7], 0x8000402C); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "mtspr 27: slow + PC + unwind");
        Check(body.find("PPC_SetSPR(ctx, 287, ctx->r[8], 0x80004030); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "mtspr 287: slow + PC + unwind");
        size_t count = 0;
        for (size_t pos = 0; (pos = body.find("ShouldUnwindRfi", pos)) != std::string::npos; pos += 15) ++count;
        Check(count == 5, "spr: solo i 5 percorsi lenti/illegali emettono ShouldUnwindRfi");
    }
    {
        // eciwx/ecowx: helper con PC + ShouldUnwindRfi; lwzx/stwx restano accessi diretti.
        const std::vector<uint32_t> words = {
            0x7C60202E, // 0x80004000: lwzx r3, 0, r4
            0x7C60226C, // 0x80004004: eciwx r3, 0, r4
            0x7C60212E, // 0x80004008: stwx r3, 0, r4
            0x7C60236C, // 0x8000400C: ecowx r3, 0, r4
            0x4E800020, // 0x80004010: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "eciwx/ecowx: nessuna non supportata");
        Check(body.find("ctx->r[3] = g_Memory.Read32(ctx->r[4]);") != std::string::npos, "lwzx: accesso diretto");
        Check(body.find("ctx->r[3] = PPC_Eciwx(ctx, ctx->r[4], 0x80004004); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "eciwx: helper + PC + unwind");
        Check(body.find("g_Memory.Write32(ctx->r[4], ctx->r[3]);") != std::string::npos, "stwx: accesso diretto");
        Check(body.find("PPC_Ecowx(ctx, ctx->r[4], ctx->r[3], 0x8000400C); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "ecowx: helper + PC + unwind");
        size_t count = 0;
        for (size_t pos = 0; (pos = body.find("ShouldUnwindRfi", pos)) != std::string::npos; pos += 15) ++count;
        Check(count == 2, "eciwx/ecowx: solo i 2 percorsi emettono ShouldUnwindRfi");
    }
    {
        // lswx: helper con campi rA/rB + PC + ShouldUnwindRfi; lswi resta PPC_Lsw diretto.
        const std::vector<uint32_t> words = {
            0x7FC0242A, // 0x80004000: lswx r30, 0, r4
            0x7FDF242A, // 0x80004004: lswx r30, 31, r4
            0x7FE42CAA, // 0x80004008: lswi r31, r4, 5
            0x4E800020, // 0x8000400C: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "lswx/lswi: nessuna non supportata");
        Check(body.find("PPC_Lswx(ctx, 30, 0, 4, ctx->xer & 0x7Fu, 0x80004000); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "lswx r30,0,r4: helper + campi + PC + unwind");
        Check(body.find("PPC_Lswx(ctx, 30, 31, 4, ctx->xer & 0x7Fu, 0x80004004); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "lswx r30,31,r4: helper + campi + PC + unwind");
        Check(body.find("PPC_Lsw(ctx, 31, ctx->r[4], 5u);") != std::string::npos, "lswi: PPC_Lsw diretto senza unwind");
        size_t count = 0;
        for (size_t pos = 0; (pos = body.find("ShouldUnwindRfi", pos)) != std::string::npos; pos += 15) ++count;
        Check(count == 2, "lswx/lswi: solo i 2 lswx emettono ShouldUnwindRfi");
    }
    {
        // dcbi: controllo privilegio con PC; gli altri sync/cache/tlb restano nop.
        const std::vector<uint32_t> words = {
            0x7C0003AC, // 0x80004000: dcbi r0, r0
            0x7C0004AC, // 0x80004004: sync/cache/tlb nop
            0x4E800020, // 0x80004008: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "dcbi: nessuna non supportata");
        Check(lifter.diagnostics.syncCacheTlbNoops == 1, "dcbi: non conta come sync/cache/tlb nop");
        Check(body.find("if (PPC_Dcbi(ctx, 0x80004000)) return;") != std::string::npos,
              "dcbi: controllo PR + PC");
        Check(body.find("/* sync/cache/tlb nop */;") != std::string::npos, "sync/cache/tlb: resta nop");
    }
    {
        // dcbz_l: helper con EA + PC + ShouldUnwindRfi (op4 xo10=1014).
        const std::vector<uint32_t> words = {
            0x100027EC, // 0x80004000: dcbz_l 0, 0, r4
            0x10032FEC, // 0x80004004: dcbz_l 0, r3, r5
            0x4E800020, // 0x80004008: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "dcbz_l: nessuna non supportata");
        Check(body.find("PPC_DcbzL(ctx, ctx->r[4], 0x80004000); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "dcbz_l rA=0: helper + EA + PC + unwind");
        Check(body.find("PPC_DcbzL(ctx, ctx->r[3] + ctx->r[5], 0x80004004); if (g_Memory.ShouldUnwindRfi(ctx)) return;") != std::string::npos,
              "dcbz_l rA!=0: helper + somma + PC + unwind");
    }
    {
        // lwarx/stwcx.: prenotazione e CR0 condizionati al successo.
        const std::vector<uint32_t> words = {
            0x7C602028, // 0x80004000: lwarx r3, 0, r4
            0x7C60212D, // 0x80004004: stwcx. r3, 0, r4
            0x4E800020, // 0x80004008: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(body.find("ctx->reserveAddr = ea; ctx->reserved = true;") != std::string::npos,
              "lwarx: prenota ea");
        Check(body.find("bool ok = ctx->reserved && ea == ctx->reserveAddr;") != std::string::npos,
              "stwcx.: richiede riserva su stesso indirizzo");
        Check(body.find("ctx->SetCRField(0, (ok ? 2u : 0u) | ((ctx->xer >> 31) & 1u));") != std::string::npos,
              "stwcx.: CR0 EQ solo se ok");
    }
    {
        // lmw/stmw: base rA calcolata una volta (rA sovrascritto non sposta le word).
        const std::vector<uint32_t> words = {
            0xB8630000, // 0x80004000: lmw r3, 0(r3)
            0xBC630000, // 0x80004004: stmw r3, 0(r3)
            0x4E800020, // 0x80004008: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "lmw/stmw: nessuna non supportata");
        Check(body.find("uint32_t ea = ctx->r[3] + (int32_t)0;") != std::string::npos,
              "lmw/stmw: base ea una volta");
        Check(body.find("ctx->r[3] = g_Memory.Read32(ea);") != std::string::npos &&
              body.find("ctx->r[4] = g_Memory.Read32(ea + 4);") != std::string::npos &&
              body.find("ctx->r[31] = g_Memory.Read32(ea + 112);") != std::string::npos,
              "lmw: word sequenziali da ea");
        Check(body.find("g_Memory.Write32(ea, ctx->r[3]);") != std::string::npos &&
              body.find("g_Memory.Write32(ea + 4, ctx->r[4]);") != std::string::npos,
              "stmw: word sequenziali da ea");
    }
    {
        // bclr/bcctr: LR aggiornato solo se il branch condizionale e' preso; target mascherato.
        const std::vector<uint32_t> words = {
            0x4D820021, // 0x80004000: bclrl condizionale (BO=12, BI=2)
            0x4D820421, // 0x80004004: bcctrl condizionale (BO=12, BI=2)
            0x4E800020, // 0x80004008: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "bclrl/bcctrl: nessuna non supportata");
        Check(body.find("if (EvaluateCondition(ctx, 12, 2)) { uint32_t target = ctx->lr & ~3u; ctx->lr = 0x80004004;") != std::string::npos,
              "bclrl: LR scritto dentro la condizione + target mascherato");
        Check(body.find("if (EvaluateCondition(ctx, 12, 2)) { ctx->lr = 0x80004008; uint32_t target = ctx->ctr & ~3u; g_Memory.DispatchIndirectBranch(ctx, target); }") != std::string::npos,
              "bcctrl: LR scritto dentro la condizione + target mascherato, niente switch su label interne");
        Check(body.find("ctx->lr = 0x80004008; uint32_t target = ctx->ctr & ~3u; ctx->pc = target; switch") == std::string::npos,
              "bcctrl: nessuno switch su label interne");
    }
    {
        // bctrl verso un thunk assorbito nel range della funzione (dopo un blr) non deve
        // saltare a una label interna: il thunk deve tornare a pc+4 con il frame intatto.
        const std::vector<uint32_t> words = {
            0x4E800421, // 0x80004000: bctrl
            0x4E800020, // 0x80004004: blr
            0x7C641B78, // 0x80004008: mr r4, r3 (thunk interno dopo blr)
            0x4E800020, // 0x8000400C: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(body.find("ctx->lr = 0x80004004; uint32_t target = ctx->ctr & ~3u; g_Memory.DispatchIndirectBranch(ctx, target);") != std::string::npos,
              "bctrl: dispatch indiretto invece di goto a label interna");
        Check(body.find("switch (target)") == std::string::npos && body.find("goto loc_0x80004008") == std::string::npos,
              "bctrl: nessun case verso thunk interno");
    }
    {
        // Emissione FP/PS verso gli helper PPC_Fp*/PPC_FpPs* (fedelta' FPU/PS 750CL).
        const std::vector<uint32_t> words = {
            0xEC2200F2, // fmuls f1, f2, f3
            0xFC811040, // fcmpo cr1, f1, f2
            0x1022193A, // ps_madd f1, f2, f3, f4
            0xE0230000, // psq_l f1, 0(r3), 0, 0
            0xEC201030, // fres f1, f2
            0xFC20102C, // fsqrt f1, f2
            0x4E800020, // blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "fp/ps emission: nessuna non supportata");
        Check(body.find("PPC_FpBinary(ctx, 1, ctx->f[2].d, PPC_FpForce25Bit(ctx->f[3].d), PPC_FP_MUL, true);") != std::string::npos,
              "fmuls usa force25 + PPC_FpBinary");
        Check(body.find("PPC_FpCompare(ctx, 1, ctx->f[1].d, ctx->f[2].d, true);") != std::string::npos,
              "fcmpo ordina e mappa crfD");
        Check(body.find("PPC_FpPsMadd(ctx, 1, ctx->f[2].ps[0],") != std::string::npos,
              "ps_madd verso PPC_FpPsMadd");
        Check(body.find("if (DequantizeLoad(ctx, 1, ctx->r[3] + 0, false, 0, false, 0x8000400C)) return;") != std::string::npos,
              "psq_l verso DequantizeLoad");
        Check(body.find("PPC_FpRes(ctx, 1, ctx->f[2].d);") != std::string::npos,
              "fres verso PPC_FpRes");
        Check(body.find("PPC_FpSqrt(ctx, 1, ctx->f[2].d, false);") != std::string::npos,
              "fsqrt verso PPC_FpSqrt");
    }
    {
        // MSR[FP]: gate PPC_FpAvailable prima di ogni istruzione FP/PS/PSQ.
        const std::vector<uint32_t> words = {
            0xC0230000, // 0x80004000: lfs f1, 0(r3)
            0x7C2327AE, // 0x80004004: stfiwx f1, r3, r4
            0xFC22182A, // 0x80004008: fadd f1, f2, f3
            0x1022182A, // 0x8000400C: ps_add f1, f2, f3, f4 (fC=0)
            0xE0230000, // 0x80004010: psq_l f1, 0(r3), 0, 0
            0x4E800020, // 0x80004014: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "fp-unavailable: nessuna non supportata");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x80004000)) return; { uint32_t u = g_Memory.Read32(ctx->r[3] + 0);") != std::string::npos,
              "lfs: gate FP prima del load");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x80004004)) return; { uint32_t u = (uint32_t)ctx->f[1].u64; g_Memory.Write32(") != std::string::npos,
              "stfiwx: gate FP prima dello store");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x80004008)) return; PPC_FpBinary(ctx, 1,") != std::string::npos,
              "fadd: gate FP + helper");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x8000400C)) return; PPC_FpPsBinary(ctx, 1,") != std::string::npos,
              "ps_add: gate FP + helper");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x80004010)) return; if (DequantizeLoad(ctx, 1, ctx->r[3] + 0, false, 0, false, 0x80004010)) return;") != std::string::npos,
              "psq_l: gate FP + helper");
        size_t count = 0;
        for (size_t pos = 0; (pos = body.find("PPC_FpAvailable", pos)) != std::string::npos; pos += 15) ++count;
        Check(count == 5, "fp-unavailable: solo le 5 istruzioni FP/PS/PSQ hanno il gate");
    }
    {
        // Encoding FP invalido: ILLEGAL prima del gate FP, nessun gate emesso.
        const std::vector<uint32_t> words = {
            0x1022192A, // 0x80004000: ps_add con fC=4 (encoding invalido)
            0x4E800020, // 0x80004004: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "fp invalid: non conta come unsupported");
        Check(body.find("if (PPC_ProgramException(ctx, PPC_PROGRAM_ILLEGAL, 0x80004000)) return;") != std::string::npos,
              "fp invalid: ILLEGAL emesso");
        Check(body.find("PPC_FpAvailable") == std::string::npos,
              "fp invalid: nessun gate FP prima di ILLEGAL");
    }
    {
        // dcbz_l e codifiche non supportate non hanno il gate FP.
        const std::vector<uint32_t> words = {
            0x10002FEC, // 0x80004000: dcbz_l 0, 0, r5
            0xEC000000, // 0x80004004: op59 XO non supportato (xo5=0)
            0x4E800020, // 0x80004008: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "dcbz_l/unsupported: invalid encoding not unsupported");
        Check(body.find("PPC_FpAvailable") == std::string::npos, "dcbz_l/unsupported: niente gate FP");
        Check(body.find("PPC_ProgramException(ctx, PPC_PROGRAM_ILLEGAL, 0x80004004)") != std::string::npos, "op59 xo0 invalido -> ILLEGAL");
        Check(body.find("PPC_DcbzL(ctx, ctx->r[5], 0x80004000);") != std::string::npos, "dcbz_l resta emesso");
    }
    {
        // PSQ D-form/indexed/update: nuove firme (indexed, PC) e rA aggiornato solo dopo successo.
        const std::vector<uint32_t> words = {
            0xE4230004, // 0x80004000: psq_lu f1, 4(r3), 0, 0
            0xF0230000, // 0x80004004: psq_st f1, 0(r3), 0, 0
            0xF4230004, // 0x80004008: psq_stu f1, 4(r3), 0, 0
            0x1023200C, // 0x8000400C: psq_lx f1, r3, r4, 0, 0
            0x1023204C, // 0x80004010: psq_lux f1, r3, r4, 0, 0
            0x1023200E, // 0x80004014: psq_stx f1, r3, r4, 0, 0
            0x1023204E, // 0x80004018: psq_stux f1, r3, r4, 0, 0
            0x4E800020, // 0x8000401C: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "psq d/x/update: nessuna non supportata");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x80004000)) return; { uint32_t ea = ctx->r[3] + 4; if (DequantizeLoad(ctx, 1, ea, false, 0, false, 0x80004000)) return; ctx->r[3] = ea; }") != std::string::npos,
              "psq_lu: gate + helper + update rA");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x80004004)) return; if (QuantizeStore(ctx, 1, ctx->r[3] + 0, false, 0, false, 0x80004004)) return;") != std::string::npos,
              "psq_st: gate + helper");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x80004008)) return; { uint32_t ea = ctx->r[3] + 4; if (QuantizeStore(ctx, 1, ea, false, 0, false, 0x80004008)) return; ctx->r[3] = ea; }") != std::string::npos,
              "psq_stu: gate + helper + update rA");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x8000400C)) return; if (DequantizeLoad(ctx, 1, ctx->r[3] + ctx->r[4], false, 0, true, 0x8000400C)) return;") != std::string::npos,
              "psq_lx: gate + helper indexed");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x80004010)) return; { uint32_t ea = ctx->r[3] + ctx->r[4]; if (DequantizeLoad(ctx, 1, ea, false, 0, true, 0x80004010)) return; ctx->r[3] = ea; }") != std::string::npos,
              "psq_lux: gate + helper indexed + update rA");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x80004014)) return; if (QuantizeStore(ctx, 1, ctx->r[3] + ctx->r[4], false, 0, true, 0x80004014)) return;") != std::string::npos,
              "psq_stx: gate + helper indexed");
        Check(body.find("if (!PPC_FpAvailable(ctx, 0x80004018)) return; { uint32_t ea = ctx->r[3] + ctx->r[4]; if (QuantizeStore(ctx, 1, ea, false, 0, true, 0x80004018)) return; ctx->r[3] = ea; }") != std::string::npos,
              "psq_stux: gate + helper indexed + update rA");
    }
    {
        // Codifiche non valide dcbz_l/dcbi: ILLEGAL al PC; la dcbi valida resta tale.
        const std::vector<uint32_t> words = {
            0x10202FEC, // 0x80004000: dcbz_l rD=1 non valido
            0x10002FED, // 0x80004004: dcbz_l Rc=1 non valido
            0x7C2003AC, // 0x80004008: dcbi rD=1 non valido
            0x7C0003AD, // 0x8000400C: dcbi Rc=1 non valido
            0x7C0003AC, // 0x80004010: dcbi r0, r0 valido
            0x4E800020, // 0x80004014: blr
        };
        DolExecutable dol;
        MakeDol(dol, words);
        PPCLifter lifter(dol);
        std::string body = lifter.LiftFunction(dol.entryPoint);
        Check(lifter.diagnostics.unsupportedTotal == 0, "dcbz_l/dcbi invalidi: nessuna non supportata");
        Check(body.find("if (PPC_ProgramException(ctx, PPC_PROGRAM_ILLEGAL, 0x80004000)) return;") != std::string::npos,
              "dcbz_l rD!=0: ILLEGAL");
        Check(body.find("if (PPC_ProgramException(ctx, PPC_PROGRAM_ILLEGAL, 0x80004004)) return;") != std::string::npos,
              "dcbz_l Rc=1: ILLEGAL");
        Check(body.find("if (PPC_ProgramException(ctx, PPC_PROGRAM_ILLEGAL, 0x80004008)) return;") != std::string::npos,
              "dcbi rD!=0: ILLEGAL");
        Check(body.find("if (PPC_ProgramException(ctx, PPC_PROGRAM_ILLEGAL, 0x8000400C)) return;") != std::string::npos,
              "dcbi Rc=1: ILLEGAL");
        Check(body.find("if (PPC_Dcbi(ctx, 0x80004010)) return;") != std::string::npos,
              "dcbi valida: invariata");
        Check(body.find("PPC_DcbzL(") == std::string::npos, "dcbz_l invalidi: helper non emesso");
    }
    if (failures != 0) {
        std::fprintf(stderr, "%d lifter diagnostics check(s) failed\n", failures);
        return 1;
    }
    std::printf("ALL LIFTER DIAGNOSTICS TESTS PASSED\n");
    return 0;
}
