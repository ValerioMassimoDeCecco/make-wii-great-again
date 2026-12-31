#pragma once
#include <bit>
#include <cstdint>

namespace WiiPort {

// Some callers pass both words to a stub that expects a precomputed fallback.
template <typename ReadWord>
bool IsIncompleteClz64Call(uint32_t pc, uint32_t target, ReadWord read) {
    uint32_t limit = 0, cr = 0;
    if (pc < 8 || !read(pc - 8, limit) || limit != 0x38A00040 ||
        !read(pc - 4, cr) || (cr & 0xFC0007FFu) != 0x4C000182u) return false;
    static constexpr uint32_t stub[] = {
        0x2C030000, 0x4182000C, 0x7C630034, 0x4E800020, 0x7C832378, 0x4E800020
    };
    for (uint32_t i = 0; i < sizeof(stub) / sizeof(stub[0]); ++i) {
        uint32_t word = 0;
        if (!read(target + i * 4, word) || word != stub[i]) return false;
    }
    return true;
}

inline bool PPC_RegInWrappedRange(uint32_t start, uint32_t count, uint32_t reg) {
    for (uint32_t i = 0; i < count; ++i) {
        if (((start + i) & 31u) == reg) return true;
    }
    return false;
}

// Validazione encoding: rispecchia la decodifica PowerPC di riferimento (gli encoding non
// riconosciuti consegnano program exception ILLEGAL). Extra Make Wii Great Again preservati:
// parola 0 = padding/nop, fsqrts (op59 xo5=22), fsqrt/fre (op63 xo5=22/24).
inline bool PPC_IsInvalidEncoding(uint32_t raw) {
    const uint32_t op = raw >> 26;
    const uint32_t rD = (raw >> 21) & 0x1Fu;
    const uint32_t rA = (raw >> 16) & 0x1Fu;
    const uint32_t rB = (raw >> 11) & 0x1Fu;
    const uint32_t rc = raw & 1u;
    const uint32_t xo10 = (raw >> 1) & 0x3FFu;
    const uint32_t xo5 = xo10 & 0x1Fu;
    const uint32_t xo6 = xo10 & 0x3Fu;
    const uint32_t fC = (raw >> 6) & 0x1Fu;
    switch (op) {
        case 0:
            return raw != 0u;
        case 3:
            return false;
        case 4:
            switch (xo10) {
                case 0: case 32: case 64: case 96:
                    return (raw & ((3u << 21) | 1u)) != 0u;
                case 18: case 20: case 21: case 528: case 560: case 592: case 624:
                    return false;
                case 24: case 26: case 40: case 72: case 136: case 264:
                    return rA != 0u;
                case 1014:
                    return rD != 0u || rc != 0u;
                default:
                    break;
            }
            if (xo6 == 6 || xo6 == 7) return rc != 0u;
            if (xo6 == 38 || xo6 == 39) return rc != 0u || rA == 0u;
            switch (xo5) {
                case 10: case 11: case 12: case 13: case 14: case 15:
                case 23: case 25: case 28: case 29: case 30: case 31:
                    return false;
                default:
                    return true;
            }
        case 7: case 8: case 12: case 13: case 14: case 15: case 16:
        case 18: case 20: case 21: case 23: case 24: case 25: case 26:
        case 27: case 28: case 29:
        case 32: case 34: case 36: case 38: case 40: case 42: case 44:
        case 46: case 47: case 48: case 50: case 52: case 54: case 56: case 60:
            return false;
        case 10: case 11:
            return ((raw >> 21) & 1u) != 0u;
        case 17:
            return raw != 0x44000002u;
        case 19:
            if (xo10 == 0) return (raw & ((3u << 21) | (0x7Fu << 11) | 1u)) != 0u;
            if (raw == 0x4C000064u || raw == 0x4C00012Cu) return false;
            if (xo10 == 16) return false;
            switch (xo10) {
                case 33: case 129: case 193: case 225: case 257: case 289:
                case 417: case 449:
                    return rc != 0u;
                case 528:
                    return (((raw >> 21) & 0x1Fu) & 4u) == 0u;
                default:
                    return true;
            }
        case 31: {
            const uint32_t xo9 = xo10 & 0x1FFu;
            switch (xo9) {
                case 8: case 10: case 40: case 136: case 138: case 235:
                case 266: case 459: case 491:
                    return false;
                case 104: case 200: case 202: case 232: case 234:
                    return rB != 0u;
                default:
                    break;
            }
            switch (xo10) {
                case 0: case 32:
                    return ((raw >> 21) & 1u) != 0u;
                case 4: case 20: case 23: case 87: case 151: case 215: case 279:
                case 310: case 339: case 343: case 371: case 407: case 438:
                case 467: case 534: case 535: case 599: case 661: case 662:
                case 663: case 725: case 727: case 790: case 918: case 983:
                    return rc != 0u;
                case 11: case 24: case 26: case 28: case 60: case 75: case 124:
                case 284: case 316: case 412: case 444: case 476: case 536:
                case 792: case 824: case 922: case 954:
                    return false;
                case 19: case 83: case 146:
                    return rA != 0u || rB != 0u || rc != 0u;
                case 144:
                    return (raw & ((1u << 20) | 1u)) != 0u;
                case 54: case 86: case 246: case 278: case 470: case 982: case 1014:
                    return rD != 0u || rc != 0u;
                case 55: case 119: case 311: case 375:
                    return rc != 0u || rA == 0u || rA == rD;
                case 183: case 247: case 439:
                    return rc != 0u || rA == 0u;
                case 210: case 595:
                    return ((raw >> 20) & 1u) != 0u || rB != 0u || rc != 0u;
                case 242: case 659:
                    return rA != 0u || rc != 0u;
                case 306:
                    return rD != 0u || rA != 0u || rc != 0u;
                case 512:
                    return (raw & ((3u << 21) | (0x1Fu << 16) | (0x1Fu << 11) | 1u)) != 0u;
                case 533:
                    return rc != 0u || rD == rA || rD == rB;
                case 567: case 631: case 695: case 759:
                    return rc != 0u || rA == 0u;
                case 597: {
                    const uint32_t bytes = rB ? rB : 32u;
                    return rc != 0u || PPC_RegInWrappedRange(rD, (bytes + 3u) / 4u, rA);
                }
                case 598:
                    return (raw & 0xFF9FFFFFu) != 0x7C0004ACu;
                case 150:
                    return rc == 0u;
                case 854:
                    return raw != 0x7C0006ACu;
                case 566:
                    return raw != 0x7C00046Cu;
                default:
                    return true;
            }
        }
        case 33: case 35: case 41: case 43:
            return rA == 0u || rA == rD;
        case 37: case 39: case 45: case 49: case 51: case 53: case 55:
        case 57: case 61:
            return rA == 0u;
        case 59:
            switch (xo5) {
                case 18: case 20: case 21: case 22: case 25:
                case 28: case 29: case 30: case 31:
                    return false;
                case 24:
                    return rA != 0u || fC != 0u;
                default:
                    return true;
            }
        case 63:
            switch (xo10) {
                case 0: case 32:
                    return (raw & ((3u << 21) | 1u)) != 0u;
                case 12: case 14: case 15: case 40: case 72: case 136: case 264:
                    return rA != 0u;
                case 38: case 70:
                    return rA != 0u || rB != 0u;
                case 64:
                    return (raw & ((3u << 21) | (0x7Fu << 11) | 1u)) != 0u;
                case 134:
                    return (raw & ((0x7Fu << 16) | (1u << 11))) != 0u;
                case 583:
                    return rA != 0u || rB != 0u;
                case 711:
                    return (raw & ((1u << 25) | (1u << 16))) != 0u;
                default:
                    break;
            }
            switch (xo5) {
                case 18: case 20: case 21: case 22: case 23: case 24: case 25:
                case 28: case 29: case 30: case 31:
                    return false;
                case 26:
                    return rA != 0u || fC != 0u;
                default:
                    return true;
            }
        default:
            return true;
    }
}

inline uint32_t CountLeadingZeros64(uint32_t hi, uint32_t lo) {
    return hi ? (uint32_t)std::countl_zero(hi) : 32u + (uint32_t)std::countl_zero(lo);
}

// Stime hardware 750CL/Broadway (fres/frsqrte/ps_res/ps_rsqrte): non sono 1/x e
// 1/sqrt(x) esatti ma una tabella a 32 segmenti con interpolazione lineare.
struct PpcEstimateEntry { int32_t base; int32_t dec; };
inline constexpr PpcEstimateEntry kPpcFresTable[32] = {
    {0x7ff800, 0x3e1}, {0x783800, 0x3a7}, {0x70ea00, 0x371}, {0x6a0800, 0x340},
    {0x638800, 0x313}, {0x5d6200, 0x2ea}, {0x579000, 0x2c4}, {0x520800, 0x2a0},
    {0x4cc800, 0x27f}, {0x47ca00, 0x261}, {0x430800, 0x245}, {0x3e8000, 0x22a},
    {0x3a2c00, 0x212}, {0x360800, 0x1fb}, {0x321400, 0x1e5}, {0x2e4a00, 0x1d1},
    {0x2aa800, 0x1be}, {0x272c00, 0x1ac}, {0x23d600, 0x19b}, {0x209e00, 0x18b},
    {0x1d8800, 0x17c}, {0x1a9000, 0x16e}, {0x17ae00, 0x15b}, {0x14f800, 0x15b},
    {0x124400, 0x143}, {0x0fbe00, 0x143}, {0x0d3800, 0x12d}, {0x0ade00, 0x12d},
    {0x088400, 0x11a}, {0x065000, 0x11a}, {0x041c00, 0x108}, {0x020c00, 0x106},
};
inline constexpr PpcEstimateEntry kPpcFrsqrteTable[32] = {
    {0x1a7e800, -0x568}, {0x17cb800, -0x4f3}, {0x1552800, -0x48d}, {0x130c000, -0x435},
    {0x10f2000, -0x3e7}, {0x0eff000, -0x3a2}, {0x0d2e000, -0x365}, {0x0b7c000, -0x32e},
    {0x09e5000, -0x2fc}, {0x0867000, -0x2d0}, {0x06ff000, -0x2a8}, {0x05ab800, -0x283},
    {0x046a000, -0x261}, {0x0339800, -0x243}, {0x0218800, -0x226}, {0x0105800, -0x20b},
    {0x3ffa000, -0x7a4}, {0x3c29000, -0x700}, {0x38aa000, -0x670}, {0x3572000, -0x5f2},
    {0x3279000, -0x584}, {0x2fb7000, -0x524}, {0x2d26000, -0x4cc}, {0x2ac0000, -0x47e},
    {0x2881000, -0x43a}, {0x2665000, -0x3fa}, {0x2468000, -0x3c2}, {0x2287000, -0x38e},
    {0x20c1000, -0x35e}, {0x1f12000, -0x332}, {0x1d79000, -0x30a}, {0x1bf4000, -0x2e6},
};

inline double PPC_ApproxReciprocal(double value) {
    const uint64_t bits = std::bit_cast<uint64_t>(value);
    const uint64_t mantissa = bits & 0x000FFFFFFFFFFFFFull;
    const uint64_t sign = bits & 0x8000000000000000ull;
    uint64_t exponent = bits & 0x7FF0000000000000ull;
    if (mantissa == 0 && exponent == 0) return std::bit_cast<double>(sign | 0x7FF0000000000000ull);
    if (exponent == 0x7FF0000000000000ull) {
        if (mantissa == 0) return std::bit_cast<double>(sign);
        return std::bit_cast<double>(bits | 0x0008000000000000ull);
    }
    if (exponent < (895ull << 52)) return std::bit_cast<double>(sign | 0x47EFFFFFE0000000ull);
    if (exponent >= (1149ull << 52)) return std::bit_cast<double>(sign);
    exponent = 0x7FD0000000000000ull - exponent;
    const uint32_t i = (uint32_t)(mantissa >> 37);
    const PpcEstimateEntry& e = kPpcFresTable[i / 1024u];
    const uint64_t frac = (uint64_t)(e.base - (e.dec * (int32_t)(i % 1024u) + 1) / 2) << 29;
    return std::bit_cast<double>(sign | exponent | frac);
}

inline double PPC_ApproxRsqrt(double value) {
    const uint64_t bits = std::bit_cast<uint64_t>(value);
    uint64_t mantissa = bits & 0x000FFFFFFFFFFFFFull;
    const uint64_t sign = bits & 0x8000000000000000ull;
    int64_t exponent = (int64_t)(bits & 0x7FF0000000000000ull);
    if (mantissa == 0 && exponent == 0) return std::bit_cast<double>(sign | 0x7FF0000000000000ull);
    if (exponent == (int64_t)0x7FF0000000000000ull) {
        if (mantissa == 0) return std::bit_cast<double>(sign ? 0x7FF8000000000000ull : 0ull);
        return std::bit_cast<double>(bits | 0x0008000000000000ull);
    }
    if (sign) return std::bit_cast<double>(0x7FF8000000000000ull);
    if (exponent == 0) {
        do {
            exponent -= (int64_t)0x0010000000000000ull;
            mantissa <<= 1;
        } while ((mantissa & 0x0010000000000000ull) == 0);
        mantissa &= 0x000FFFFFFFFFFFFFull;
        exponent += (int64_t)0x0010000000000000ull;
    }
    const uint64_t exponentLsb = (uint64_t)exponent & 0x0010000000000000ull;
    const int64_t outExp = ((int64_t)0x3FF0000000000000ull -
                            (exponent - (int64_t)0x3FE0000000000000ull) / 2) &
                           (int64_t)0x7FF0000000000000ull;
    const uint32_t i = (uint32_t)((exponentLsb | mantissa) >> 37);
    const PpcEstimateEntry& e = kPpcFrsqrteTable[i / 2048u];
    const uint64_t frac = (uint64_t)(e.base + e.dec * (int32_t)(i % 2048u)) << 26;
    return std::bit_cast<double>((uint64_t)outExp | frac);
}

} // namespace WiiPort
