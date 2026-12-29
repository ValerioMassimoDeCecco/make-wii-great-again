#pragma once
// Semantica FPU/FPSCR allineata a DolRecomp (src/cpu/cpu.c) per il core 750CL/Broadway.
#include <bit>
#include <cmath>
#include <cstdint>
#include "wii_types.hpp"
#include "ppc_compat.hpp"

namespace WiiPort {

// Istruzione che usa FPU/PS/PSQ (come ppc_op_uses_fpu di DolRecomp); dcbz_l e
// codifiche non supportate dal lifter restano fuori.
inline bool PPC_InstrUsesFpu(uint32_t instr) {
    const uint32_t op = (instr >> 26) & 0x3Fu;
    const uint32_t xo10 = (instr >> 1) & 0x3FFu;
    const uint32_t xo5 = xo10 & 0x1Fu;
    const uint32_t xo6 = xo10 & 0x3Fu;
    switch (op) {
        case 4:
            if (xo6 == 6 || xo6 == 38 || xo6 == 7 || xo6 == 39) return true;
            if (xo10 == 1014) return false; // dcbz_l
            switch (xo10) {
                case 0: case 32: case 40: case 64: case 72: case 96:
                case 136: case 264: case 528: case 560: case 592: case 624:
                    return true;
                default: break;
            }
            switch (xo5) {
                case 10: case 11: case 12: case 13: case 14: case 15:
                case 18: case 20: case 21: case 23: case 24: case 25:
                case 26: case 28: case 29: case 30: case 31:
                    return true;
                default:
                    return false;
            }
        case 48: case 49: case 50: case 51: case 52: case 53: case 54: case 55:
        case 56: case 57: case 60: case 61:
            return true;
        case 59:
            switch (xo5) {
                case 18: case 20: case 21: case 22: case 24: case 25:
                case 28: case 29: case 30: case 31:
                    return true;
                default:
                    return false;
            }
        case 63:
            switch (xo10) {
                case 0: case 12: case 14: case 15: case 32: case 38:
                case 40: case 64: case 70: case 72: case 134:
                case 136: case 264: case 583: case 711:
                    return true;
                default: break;
            }
            switch (xo5) {
                case 18: case 20: case 21: case 22: case 23: case 24:
                case 25: case 26: case 28: case 29: case 30: case 31:
                    return true;
                default:
                    return false;
            }
        case 31:
            return xo10 == 983; // stfiwx
        default:
            return false;
    }
}

constexpr uint32_t FPSCR_FX      = 0x80000000u;
constexpr uint32_t FPSCR_FEX     = 0x40000000u;
constexpr uint32_t FPSCR_VX      = 0x20000000u;
constexpr uint32_t FPSCR_OX      = 0x10000000u;
constexpr uint32_t FPSCR_UX      = 0x08000000u;
constexpr uint32_t FPSCR_ZX      = 0x04000000u;
constexpr uint32_t FPSCR_XX      = 0x02000000u;
constexpr uint32_t FPSCR_VXSNAN  = 0x01000000u;
constexpr uint32_t FPSCR_VXISI   = 0x00800000u;
constexpr uint32_t FPSCR_VXIDI   = 0x00400000u;
constexpr uint32_t FPSCR_VXZDZ   = 0x00200000u;
constexpr uint32_t FPSCR_VXIMZ   = 0x00100000u;
constexpr uint32_t FPSCR_VXVC    = 0x00080000u;
constexpr uint32_t FPSCR_FR      = 0x00040000u;
constexpr uint32_t FPSCR_FI      = 0x00020000u;
constexpr uint32_t FPSCR_FPRF    = 0x0001F000u;
constexpr uint32_t FPSCR_VXSOFT  = 0x00000400u;
constexpr uint32_t FPSCR_VXSQRT  = 0x00000200u;
constexpr uint32_t FPSCR_VXCVI   = 0x00000100u;
constexpr uint32_t FPSCR_VE      = 0x00000080u;
constexpr uint32_t FPSCR_OE      = 0x00000040u;
constexpr uint32_t FPSCR_UE      = 0x00000020u;
constexpr uint32_t FPSCR_ZE      = 0x00000010u;
constexpr uint32_t FPSCR_XE      = 0x00000008u;
constexpr uint32_t FPSCR_NI      = 0x00000004u;
constexpr uint32_t FPSCR_VX_ANY  = 0x01F80700u;
constexpr uint32_t FPSCR_VX_INVALID = FPSCR_VXSNAN | FPSCR_VXISI | FPSCR_VXIDI | FPSCR_VXZDZ | FPSCR_VXIMZ;

inline uint64_t PPC_FpBits(double v) { return std::bit_cast<uint64_t>(v); }
inline double PPC_FpFromBits(uint64_t b) { return std::bit_cast<double>(b); }
inline bool PPC_FpIsSnan(double v) {
    const uint64_t b = PPC_FpBits(v);
    return (b & 0x7FF0000000000000ull) == 0x7FF0000000000000ull &&
           (b & 0x000FFFFFFFFFFFFFull) != 0 && (b & 0x0008000000000000ull) == 0;
}
inline double PPC_FpQuiet(double v) { return PPC_FpFromBits(PPC_FpBits(v) | 0x0008000000000000ull); }
inline double PPC_FpQnan() { return PPC_FpFromBits(0x7FF8000000000000ull); }

inline uint32_t PPC_FpClassifyF64(double v) {
    const uint64_t b = PPC_FpBits(v);
    const uint32_t sign = (uint32_t)(b >> 63);
    const uint64_t exp = b & 0x7FF0000000000000ull;
    const uint64_t frac = b & 0x000FFFFFFFFFFFFFull;
    if (exp == 0x7FF0000000000000ull) return frac ? 0x11u : (sign ? 0x09u : 0x05u);
    if (exp == 0) return frac ? (sign ? 0x18u : 0x14u) : (sign ? 0x12u : 0x02u);
    return sign ? 0x08u : 0x04u;
}
inline uint32_t PPC_FpClassifyF32(float v) {
    const uint32_t b = std::bit_cast<uint32_t>(v);
    const uint32_t sign = b >> 31;
    const uint32_t exp = b & 0x7F800000u;
    const uint32_t frac = b & 0x007FFFFFu;
    if (exp == 0x7F800000u) return frac ? 0x11u : (sign ? 0x09u : 0x05u);
    if (exp == 0) return frac ? (sign ? 0x18u : 0x14u) : (sign ? 0x12u : 0x02u);
    return sign ? 0x08u : 0x04u;
}

inline void PPC_FpFpscrUpdated(PPCContext* ctx) {
    uint32_t fpscr = ctx->fpscr;
    fpscr = (fpscr & ~FPSCR_VX) | ((fpscr & FPSCR_VX_ANY) ? FPSCR_VX : 0u);
    fpscr = (fpscr & ~FPSCR_FEX) |
            ((((fpscr >> 22) & fpscr & 0x000000F8u) != 0) ? FPSCR_FEX : 0u);
    ctx->fpscr = fpscr;
}

inline void PPC_FpSetException(PPCContext* ctx, uint32_t bit) {
    if ((ctx->fpscr & bit) != bit) ctx->fpscr |= FPSCR_FX;
    ctx->fpscr |= bit;
    PPC_FpFpscrUpdated(ctx);
}

inline void PPC_FpSetFprf(PPCContext* ctx, uint32_t value) {
    ctx->fpscr = (ctx->fpscr & ~FPSCR_FPRF) | ((value & 0x1Fu) << 12);
}

inline void PPC_FpClearFiFr(PPCContext* ctx) { ctx->fpscr &= ~(FPSCR_FI | FPSCR_FR); }

inline void PPC_FpSetFiFr(PPCContext* ctx, double exact, double rounded) {
    PPC_FpClearFiFr(ctx);
    if (std::isnan(exact) || exact == rounded) return;
    PPC_FpSetException(ctx, FPSCR_XX);
    ctx->fpscr |= FPSCR_FI;
    if (std::fabs(rounded) > std::fabs(exact)) ctx->fpscr |= FPSCR_FR;
}

inline double PPC_FpForce25Bit(double value) {
    uint64_t bits = PPC_FpBits(value);
    const uint64_t fraction = bits & 0x000FFFFFFFFFFFFFull;
    uint64_t keepMask = 0xFFFFFFFFF8000000ull;
    uint64_t round = 0x0000000008000000ull;
    if ((bits & 0x7FF0000000000000ull) == 0 && fraction != 0) {
        const unsigned shift = (unsigned)std::countl_zero(fraction) - 11u;
        if (shift < 28u) {
            keepMask = ~((1ull << (27u - shift)) - 1ull);
            round >>= shift;
        } else {
            keepMask = ~0ull;
            round = 0;
        }
    }
    bits = (bits & keepMask) + (bits & round);
    return PPC_FpFromBits(bits);
}

inline float PPC_FpForceSingle(const PPCContext* ctx, double value) {
    if (ctx->fpscr & FPSCR_NI) {
        const uint64_t bits = PPC_FpBits(value);
        if ((bits & 0x7FFFFFFFFFFFFFFFull) < 0x3810000000000000ull)
            return std::bit_cast<float>((uint32_t)(bits >> 32) & 0x80000000u);
    }
    const float result = (float)value;
    if ((ctx->fpscr & FPSCR_NI) && std::fpclassify(result) == FP_SUBNORMAL)
        return std::copysign(0.0f, result);
    return result;
}

inline double PPC_FpForceDouble(const PPCContext* ctx, double value) {
    if ((ctx->fpscr & FPSCR_NI) && std::fpclassify(value) == FP_SUBNORMAL)
        return std::copysign(0.0, value);
    return value;
}

inline double PPC_FpRoundNearestEven(double value) {
    const double lo = std::floor(value);
    const double fraction = value - lo;
    if (fraction < 0.5) return lo;
    if (fraction > 0.5) return lo + 1.0;
    return std::fmod(lo, 2.0) == 0.0 ? lo : lo + 1.0;
}

inline double PPC_FpCorrectSingleFmaTie(double a, double c, double addend, double result) {
    uint64_t bits = PPC_FpBits(result);
    if ((bits & 0x000000001FFFFFFFull) != 0x0000000010000000ull) return result;
    const double aPrime = addend - result;
    const double bPrime = result + aPrime;
    const double error = std::fma(a, c, aPrime) + (addend - bPrime);
    if (error == 0.0) return result;
    return PPC_FpFromBits((error > 0.0) == (result > 0.0) ? bits + 1 : bits - 1);
}

inline double PPC_FpSingleFmaValue(const PPCContext* ctx, double a, double c, double addend) {
    const double roundedC = PPC_FpForce25Bit(c);
    double result = std::fma(a, roundedC, addend);
    if ((ctx->fpscr & 3u) == 0)
        result = PPC_FpCorrectSingleFmaTie(a, roundedC, addend, result);
    return result;
}

inline void PPC_FpFma(PPCContext* ctx, uint32_t fD, double a, double c, double b,
                      bool single, bool subtract, bool negative) {
    const double addend = subtract ? -b : b;
    double result;
    if (!single) {
        result = std::fma(a, c, addend);
    } else {
        result = PPC_FpSingleFmaValue(ctx, a, c, addend);
        result = (double)(float)result;
    }

    if (std::isnan(result)) {
        uint32_t invalid = 0;
        if (PPC_FpIsSnan(a) || PPC_FpIsSnan(b) || PPC_FpIsSnan(c)) invalid |= FPSCR_VXSNAN;
        PPC_FpClearFiFr(ctx);
        if (std::isnan(a)) result = PPC_FpQuiet(a);
        else if (std::isnan(b)) result = PPC_FpQuiet(b);
        else if (std::isnan(c)) result = PPC_FpQuiet(c);
        else {
            const bool invalidMultiply = (a == 0.0 && std::isinf(c)) || (std::isinf(a) && c == 0.0);
            invalid |= invalidMultiply ? FPSCR_VXIMZ : FPSCR_VXISI;
            result = PPC_FpQnan();
        }
        if (invalid) {
            PPC_FpSetException(ctx, invalid);
            if (ctx->fpscr & FPSCR_VE) return;
        }
    } else if (std::isinf(a) || std::isinf(b) || std::isinf(c)) {
        PPC_FpClearFiFr(ctx);
    }

    if (negative && !std::isnan(result)) result = -result;
    PPC_FpSetFprf(ctx, single ? PPC_FpClassifyF32((float)result) : PPC_FpClassifyF64(result));
    if (single) {
        const float r = (float)result;
        ctx->f[fD].d = (double)r;
        ctx->f[fD].ps[0] = r;
        ctx->f[fD].ps[1] = r;
    } else {
        ctx->f[fD].d = result;
        ctx->f[fD].ps[0] = (float)result;
    }
}

enum PpcFpBinaryOp : uint32_t { PPC_FP_ADD = 0, PPC_FP_SUB = 1, PPC_FP_MUL = 2, PPC_FP_DIV = 3 };

inline void PPC_FpBinary(PPCContext* ctx, uint32_t fD, double a, double b,
                         PpcFpBinaryOp op, bool single) {
    double value;
    switch (op) {
        case PPC_FP_ADD: value = a + b; break;
        case PPC_FP_SUB: value = a - b; break;
        case PPC_FP_MUL: value = a * b; break;
        default:         value = a / b; break;
    }

    uint32_t exception = 0;
    if (op == PPC_FP_DIV && std::isinf(value) && b == 0.0) {
        exception = FPSCR_ZX;
    } else if (std::isnan(value)) {
        if (PPC_FpIsSnan(a) || PPC_FpIsSnan(b)) exception = FPSCR_VXSNAN;
        PPC_FpClearFiFr(ctx);
        if (std::isnan(a)) value = PPC_FpQuiet(a);
        else if (std::isnan(b)) value = PPC_FpQuiet(b);
        else if (op == PPC_FP_MUL) { value = PPC_FpQnan(); exception = FPSCR_VXIMZ; }
        else if (op == PPC_FP_DIV) { value = PPC_FpQnan(); exception = b == 0.0 ? FPSCR_VXZDZ : FPSCR_VXIDI; }
        else { value = PPC_FpQnan(); exception = FPSCR_VXISI; }
    } else if ((op == PPC_FP_ADD || op == PPC_FP_SUB) && (std::isinf(a) || std::isinf(b))) {
        PPC_FpClearFiFr(ctx);
    }

    if (exception) PPC_FpSetException(ctx, exception);
    if ((exception & FPSCR_VX_INVALID) && (ctx->fpscr & FPSCR_VE)) return;
    if (exception == FPSCR_ZX && (ctx->fpscr & FPSCR_ZE)) return;

    if (single) {
        const float rounded = PPC_FpForceSingle(ctx, value);
        if (std::isfinite(value)) PPC_FpSetFiFr(ctx, value, (double)rounded);
        ctx->f[fD].d = (double)rounded;
        ctx->f[fD].ps[0] = rounded;
        ctx->f[fD].ps[1] = rounded;
        PPC_FpSetFprf(ctx, PPC_FpClassifyF32(rounded));
    } else {
        value = PPC_FpForceDouble(ctx, value);
        ctx->f[fD].d = value;
        ctx->f[fD].ps[0] = (float)value;
        if (op == PPC_FP_MUL) PPC_FpClearFiFr(ctx);
        PPC_FpSetFprf(ctx, PPC_FpClassifyF64(value));
    }
}

inline void PPC_FpSqrt(PPCContext* ctx, uint32_t fD, double value, bool single) {
    uint32_t exception = 0;
    double result;
    if (std::isnan(value)) {
        if (PPC_FpIsSnan(value)) exception = FPSCR_VXSNAN;
        result = PPC_FpQuiet(value);
        PPC_FpClearFiFr(ctx);
    } else if (value < 0.0) {
        exception = FPSCR_VXSQRT;
        result = PPC_FpQnan();
        PPC_FpClearFiFr(ctx);
    } else {
        result = std::sqrt(value);
    }
    if (exception) {
        PPC_FpSetException(ctx, exception);
        if ((exception & FPSCR_VX_INVALID) && (ctx->fpscr & FPSCR_VE)) return;
    }
    if (single) {
        const float rounded = PPC_FpForceSingle(ctx, result);
        if (std::isfinite(result)) PPC_FpSetFiFr(ctx, result, (double)rounded);
        ctx->f[fD].d = (double)rounded;
        ctx->f[fD].ps[0] = rounded;
        ctx->f[fD].ps[1] = rounded;
        PPC_FpSetFprf(ctx, PPC_FpClassifyF32(rounded));
    } else {
        result = PPC_FpForceDouble(ctx, result);
        ctx->f[fD].d = result;
        ctx->f[fD].ps[0] = (float)result;
        PPC_FpSetFprf(ctx, PPC_FpClassifyF64(result));
    }
}

inline void PPC_FpFrsp(PPCContext* ctx, uint32_t fD, double value) {
    const float rounded = PPC_FpForceSingle(ctx, value);
    if (std::isnan(value)) {
        const bool snan = PPC_FpIsSnan(value);
        if (snan) PPC_FpSetException(ctx, FPSCR_VXSNAN);
        PPC_FpClearFiFr(ctx);
        if (snan && (ctx->fpscr & FPSCR_VE)) return;
    } else {
        PPC_FpSetFiFr(ctx, value, (double)rounded);
    }
    ctx->f[fD].d = (double)rounded;
    ctx->f[fD].ps[0] = rounded;
    ctx->f[fD].ps[1] = rounded;
    PPC_FpSetFprf(ctx, PPC_FpClassifyF32(rounded));
}

inline void PPC_FpFctiw(PPCContext* ctx, uint32_t fD, double value, bool towardZero) {
    double rounded;
    switch (towardZero ? 1u : (ctx->fpscr & 3u)) {
        case 1: rounded = std::trunc(value); break;
        case 2: rounded = std::ceil(value); break;
        case 3: rounded = std::floor(value); break;
        default: rounded = PPC_FpRoundNearestEven(value); break;
    }

    uint32_t result;
    bool invalid = false;
    if (std::isnan(value)) {
        if (PPC_FpIsSnan(value)) PPC_FpSetException(ctx, FPSCR_VXSNAN);
        result = 0x80000000u;
        invalid = true;
    } else if (rounded >= 2147483648.0) {
        result = 0x7FFFFFFFu;
        invalid = true;
    } else if (rounded < -2147483648.0) {
        result = 0x80000000u;
        invalid = true;
    } else {
        result = (uint32_t)(int32_t)rounded;
    }

    PPC_FpClearFiFr(ctx);
    if (invalid) {
        PPC_FpSetException(ctx, FPSCR_VXCVI);
    } else if (rounded != value) {
        PPC_FpSetException(ctx, FPSCR_XX);
        ctx->fpscr |= FPSCR_FI;
        if (std::fabs(rounded) > std::fabs(value)) ctx->fpscr |= FPSCR_FR;
    }
    if (invalid && (ctx->fpscr & FPSCR_VE)) return;
    ctx->f[fD].u64 = 0xFFF8000000000000ull | result |
                     ((result == 0 && std::signbit(value)) ? 0x100000000ull : 0ull);
    ctx->f[fD].ps[0] = (float)ctx->f[fD].d;
}

inline void PPC_FpCompare(PPCContext* ctx, uint32_t crfd, double a, double b, bool ordered) {
    uint32_t compare;
    if (std::isnan(a) || std::isnan(b)) {
        compare = 1u;
        if (PPC_FpIsSnan(a) || PPC_FpIsSnan(b)) {
            PPC_FpSetException(ctx, FPSCR_VXSNAN);
            if (ordered && (ctx->fpscr & FPSCR_VE) == 0)
                PPC_FpSetException(ctx, FPSCR_VXVC);
        } else if (ordered) {
            PPC_FpSetException(ctx, FPSCR_VXVC);
        }
    } else if (a < b) {
        compare = 8u;
    } else if (a > b) {
        compare = 4u;
    } else {
        compare = 2u;
    }
    ctx->fpscr = (ctx->fpscr & ~(0xFu << 12)) | (compare << 12);
    ctx->SetCRField(crfd, compare);
}

inline void PPC_FpRes(PPCContext* ctx, uint32_t fD, double value) {
    if (value == 0.0) {
        PPC_FpSetException(ctx, FPSCR_ZX);
        PPC_FpClearFiFr(ctx);
        if (ctx->fpscr & FPSCR_ZE) return;
    } else if (PPC_FpIsSnan(value)) {
        PPC_FpSetException(ctx, FPSCR_VXSNAN);
        PPC_FpClearFiFr(ctx);
        if (ctx->fpscr & FPSCR_VE) return;
    } else if (std::isnan(value) || std::isinf(value)) {
        PPC_FpClearFiFr(ctx);
    }
    const double result = PPC_ApproxReciprocal(value);
    PPC_FpSetFprf(ctx, PPC_FpClassifyF32((float)result));
    ctx->f[fD].d = result;
    ctx->f[fD].ps[0] = (float)result;
    ctx->f[fD].ps[1] = ctx->f[fD].ps[0];
}

inline void PPC_FpRsqrte(PPCContext* ctx, uint32_t fD, double value) {
    if (value < 0.0) {
        PPC_FpSetException(ctx, FPSCR_VXSQRT);
        PPC_FpClearFiFr(ctx);
        if (ctx->fpscr & FPSCR_VE) return;
    } else if (value == 0.0) {
        PPC_FpSetException(ctx, FPSCR_ZX);
        PPC_FpClearFiFr(ctx);
        if (ctx->fpscr & FPSCR_ZE) return;
    } else if (PPC_FpIsSnan(value)) {
        PPC_FpSetException(ctx, FPSCR_VXSNAN);
        PPC_FpClearFiFr(ctx);
        if (ctx->fpscr & FPSCR_VE) return;
    } else if (std::isnan(value) || std::isinf(value)) {
        PPC_FpClearFiFr(ctx);
    }
    const double result = PPC_ApproxRsqrt(value);
    PPC_FpSetFprf(ctx, PPC_FpClassifyF64(result));
    ctx->f[fD].d = result;
    ctx->f[fD].ps[0] = (float)result;
}

inline void PPC_FpMtfsf(PPCContext* ctx, uint32_t fm, uint32_t val) {
    uint32_t mask = 0;
    for (uint32_t i = 0; i < 8; ++i)
        if (fm & (1u << (7 - i))) mask |= 0xFu << (28 - i * 4);
    ctx->fpscr = (ctx->fpscr & ~mask) | (val & mask);
    PPC_FpFpscrUpdated(ctx);
}

inline void PPC_FpMtfsfi(PPCContext* ctx, uint32_t crfD, uint32_t imm) {
    const uint32_t shift = 28 - (crfD & 7u) * 4;
    ctx->fpscr = (ctx->fpscr & ~(0xFu << shift)) | ((imm & 0xFu) << shift);
    PPC_FpFpscrUpdated(ctx);
}

inline void PPC_FpMcrfs(PPCContext* ctx, uint32_t crfD, uint32_t crfS) {
    const uint32_t shift = 28 - (crfS & 7u) * 4;
    const uint32_t field = (ctx->fpscr >> shift) & 0xFu;
    ctx->fpscr &= ~((0xFu << shift) & 0x83F80700u);
    PPC_FpFpscrUpdated(ctx);
    ctx->SetCRField(crfD & 7u, field);
}

inline void PPC_FpMtfsb0(PPCContext* ctx, uint32_t bit) {
    ctx->fpscr &= ~(0x80000000u >> bit);
    PPC_FpFpscrUpdated(ctx);
}

inline void PPC_FpMtfsb1(PPCContext* ctx, uint32_t bit) {
    const uint32_t mask = 0x80000000u >> bit;
    if (mask & FPSCR_VX_ANY) PPC_FpSetException(ctx, mask);
    else ctx->fpscr |= mask;
    PPC_FpFpscrUpdated(ctx);
}

// paired-single: i valori sono float nel nostro stato, ma i calcoli seguono il
// modello f64->f32 di DolRecomp (NaN preferiti, precisione moltiplicatore 25 bit, FMA).
inline void PPC_FpPsWrite(PPCContext* ctx, uint32_t fD, double ps0, double ps1) {
    const float f0 = (float)ps0, f1 = (float)ps1;
    ctx->f[fD].ps[0] = f0;
    ctx->f[fD].ps[1] = f1;
    ctx->f[fD].d = (double)f0;
    PPC_FpSetFprf(ctx, PPC_FpClassifyF32(f0));
}

inline double PPC_FpPsBinaryNan(double a, double b, double result) {
    if (std::isnan(a)) return PPC_FpQuiet(a);
    if (std::isnan(b)) return PPC_FpQuiet(b);
    if (std::isnan(result)) return PPC_FpQnan();
    return result;
}

inline double PPC_FpPsFmaNan(double a, double b, double c, double result) {
    if (std::isnan(a)) return PPC_FpQuiet(a);
    if (std::isnan(b)) return PPC_FpQuiet(b);
    if (std::isnan(c)) return PPC_FpQuiet(c);
    if (std::isnan(result)) return PPC_FpQnan();
    return result;
}

inline void PPC_FpPsBinary(PPCContext* ctx, uint32_t fD, double a0, double a1,
                           double b0, double b1, PpcFpBinaryOp op) {
    double r0, r1;
    if (op == PPC_FP_ADD) { r0 = a0 + b0; r1 = a1 + b1; }
    else if (op == PPC_FP_SUB) { r0 = a0 - b0; r1 = a1 - b1; }
    else { r0 = a0 / b0; r1 = a1 / b1; }
    PPC_FpPsWrite(ctx, fD, PPC_FpPsBinaryNan(a0, b0, r0), PPC_FpPsBinaryNan(a1, b1, r1));
}

inline void PPC_FpPsMul(PPCContext* ctx, uint32_t fD, double a0, double a1, double c0, double c1) {
    const double m0 = PPC_FpForce25Bit(c0), m1 = PPC_FpForce25Bit(c1);
    PPC_FpPsWrite(ctx, fD,
                  PPC_FpPsBinaryNan(a0, c0, a0 * m0),
                  PPC_FpPsBinaryNan(a1, c1, a1 * m1));
}

inline void PPC_FpPsMuls(PPCContext* ctx, uint32_t fD, double a0, double a1, double c0, double c1, bool sel1) {
    const double cv = sel1 ? c1 : c0;
    const double scalar = PPC_FpForce25Bit(cv);
    PPC_FpPsWrite(ctx, fD,
                  PPC_FpPsBinaryNan(a0, cv, a0 * scalar),
                  PPC_FpPsBinaryNan(a1, cv, a1 * scalar));
}

inline void PPC_FpPsMadd(PPCContext* ctx, uint32_t fD, double a0, double a1,
                         double b0, double b1, double c0, double c1,
                         bool subtract, bool negative) {
    double r0 = PPC_FpSingleFmaValue(ctx, a0, c0, subtract ? -b0 : b0);
    double r1 = PPC_FpSingleFmaValue(ctx, a1, c1, subtract ? -b1 : b1);
    r0 = PPC_FpPsFmaNan(a0, b0, c0, r0);
    r1 = PPC_FpPsFmaNan(a1, b1, c1, r1);
    if (negative) {
        r0 = (double)(float)r0;
        r1 = (double)(float)r1;
        if (!std::isnan(r0)) r0 = -r0;
        if (!std::isnan(r1)) r1 = -r1;
    }
    PPC_FpPsWrite(ctx, fD, r0, r1);
}

inline void PPC_FpPsMadds(PPCContext* ctx, uint32_t fD, double a0, double a1,
                          double b0, double b1, double c0, double c1, bool sel1) {
    const double cs = sel1 ? c1 : c0;
    double r0 = PPC_FpSingleFmaValue(ctx, a0, cs, b0);
    double r1 = PPC_FpSingleFmaValue(ctx, a1, cs, b1);
    r0 = PPC_FpPsFmaNan(a0, b0, cs, r0);
    r1 = PPC_FpPsFmaNan(a1, b1, cs, r1);
    PPC_FpPsWrite(ctx, fD, r0, r1);
}

inline void PPC_FpPsSum(PPCContext* ctx, uint32_t fD, double a0, double a1, double b0, double b1,
                        double c0, double c1, bool sum1) {
    (void)a1; (void)b0;
    const double sum = PPC_FpPsBinaryNan(a0, b1, a0 + b1);
    if (sum1) PPC_FpPsWrite(ctx, fD, c0, sum);
    else PPC_FpPsWrite(ctx, fD, sum, c1);
}

inline void PPC_FpPsRes(PPCContext* ctx, uint32_t fD, double a, double b) {
    if (a == 0.0 || b == 0.0) {
        PPC_FpSetException(ctx, FPSCR_ZX);
        PPC_FpClearFiFr(ctx);
    }
    if (PPC_FpIsSnan(a) || PPC_FpIsSnan(b)) PPC_FpSetException(ctx, FPSCR_VXSNAN);
    if (std::isnan(a) || std::isinf(a) || std::isnan(b) || std::isinf(b)) PPC_FpClearFiFr(ctx);
    const double r0 = PPC_ApproxReciprocal(a), r1 = PPC_ApproxReciprocal(b);
    ctx->f[fD].ps[0] = (float)r0;
    ctx->f[fD].ps[1] = (float)r1;
    ctx->f[fD].d = (double)ctx->f[fD].ps[0];
    PPC_FpSetFprf(ctx, PPC_FpClassifyF32((float)r0));
}

inline void PPC_FpPsRsqrte(PPCContext* ctx, uint32_t fD, double a, double b) {
    if (a == 0.0 || b == 0.0) {
        PPC_FpSetException(ctx, FPSCR_ZX);
        PPC_FpClearFiFr(ctx);
    }
    if (a < 0.0 || b < 0.0) {
        PPC_FpSetException(ctx, FPSCR_VXSQRT);
        PPC_FpClearFiFr(ctx);
    }
    if (PPC_FpIsSnan(a) || PPC_FpIsSnan(b)) PPC_FpSetException(ctx, FPSCR_VXSNAN);
    if (std::isnan(a) || std::isinf(a) || std::isnan(b) || std::isinf(b)) PPC_FpClearFiFr(ctx);
    const double r0 = PPC_ApproxRsqrt(a), r1 = PPC_ApproxRsqrt(b);
    ctx->f[fD].ps[0] = (float)r0;
    ctx->f[fD].ps[1] = (float)r1;
    ctx->f[fD].d = (double)ctx->f[fD].ps[0];
    PPC_FpSetFprf(ctx, PPC_FpClassifyF32((float)r0));
}

} // namespace WiiPort
