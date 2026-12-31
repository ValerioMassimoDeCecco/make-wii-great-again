#include "ppc_compat.hpp"
#include "wii_mouse_input.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>

namespace {
bool CheckEstimateTables() {
    using namespace WiiPort;
    // Input vettori: Dolphin Source/UnitTests/Core/PowerPC/TestValues.h (double_test_values).
    static constexpr std::array<uint64_t, 57> inputs = {
        0x0000000000000000ull, 0x0000000000000001ull, 0x0000000001000000ull, 0x000FFFFFFFFFFFFFull,
        0x0010000000000000ull, 0x0010000000000002ull, 0x3FF0000000000000ull, 0x7FEFFFFFFFFFFFFFull,
        0x7FF0000000000000ull, 0x7FF0000000000001ull, 0x7FF7FFFFFFFFFFFFull, 0x7FF8000000000001ull,
        0x7FFFFFFFFFFFFFFFull, 0x8000000000000000ull, 0x8000000000000001ull, 0x8000000001000000ull,
        0x800FFFFFFFFFFFFFull, 0x8010000000000000ull, 0x8010000000000002ull, 0xBFF0000000000000ull,
        0xFFEFFFFFFFFFFFFFull, 0xFFF0000000000000ull, 0xFFF0000000000001ull, 0xFFF7FFFFFFFFFFFFull,
        0xFFF8000000000001ull, 0xFFFFFFFFFFFFFFFFull,
        0x3800000000000000ull, 0x3810000000000000ull, 0xB800000000000000ull, 0xB810000000000000ull,
        0x3800123456789ABCull, 0x3810123456789ABCull, 0xB800123456789ABCull, 0xB810123456789ABCull,
        0x3680000000000000ull, 0x36A0000000000000ull, 0x36B0000000000000ull, 0xB680000000000000ull,
        0xB6A0000000000000ull, 0xB6B0000000000000ull, 0x3680123456789ABCull, 0x36A0123456789ABCull,
        0x36B0123456789ABCull, 0xB680123456789ABCull, 0xB6A0123456789ABCull, 0xB6B0123456789ABCull,
        0x47C0000000000000ull, 0x47D0000000000000ull, 0xC7C0000000000000ull, 0xC7D0000000000000ull,
        0x37F0000000000000ull, 0x37E0000000000000ull, 0xB7F0000000000000ull, 0xB7E0000000000000ull,
        0x3FF8000000000000ull, 0x408F400000000000ull, 0xC008000000000000ull,
    };
    // Attesi: Dolphin FloatUtilsTest ApproximateReciprocalSquareRoot; i due QNaN con payload
    // conservano il payload (solo quiet bit), come fa il 750CL.
    static constexpr std::array<uint64_t, 57> rsqrte = {
        0x7FF0000000000000ull, 0x617FFE8000000000ull, 0x60BFFE8000000000ull, 0x5FE000082C000000ull,
        0x5FDFFE8000000000ull, 0x5FDFFE8000000000ull, 0x3FEFFE8000000000ull, 0x1FF000082C000000ull,
        0x0000000000000000ull, 0x7FF8000000000001ull, 0x7FFFFFFFFFFFFFFFull, 0x7FF8000000000001ull,
        0x7FFFFFFFFFFFFFFFull, 0xFFF0000000000000ull, 0x7FF8000000000000ull, 0x7FF8000000000000ull,
        0x7FF8000000000000ull, 0x7FF8000000000000ull, 0x7FF8000000000000ull, 0x7FF8000000000000ull,
        0x7FF8000000000000ull, 0x7FF8000000000000ull, 0xFFF8000000000001ull, 0xFFFFFFFFFFFFFFFFull,
        0xFFF8000000000001ull, 0xFFFFFFFFFFFFFFFFull, 0x43E69FA000000000ull, 0x43DFFE8000000000ull,
        0x7FF8000000000000ull, 0x7FF8000000000000ull, 0x43E6936060000000ull, 0x43DFED3070000000ull,
        0x7FF8000000000000ull, 0x7FF8000000000000ull, 0x44A69FA000000000ull, 0x44969FA000000000ull,
        0x448FFE8000000000ull, 0x7FF8000000000000ull, 0x7FF8000000000000ull, 0x7FF8000000000000ull,
        0x44A6936060000000ull, 0x4496936060000000ull, 0x448FED3070000000ull, 0x7FF8000000000000ull,
        0x7FF8000000000000ull, 0x7FF8000000000000ull, 0x3C069FA000000000ull, 0x3BFFFE8000000000ull,
        0x7FF8000000000000ull, 0x7FF8000000000000ull, 0x43EFFE8000000000ull, 0x43F69FA000000000ull,
        0x7FF8000000000000ull, 0x7FF8000000000000ull, 0x3FEA204000000000ull, 0x3FA0310800000000ull,
        0x7FF8000000000000ull,
    };
    static constexpr std::array<uint64_t, 57> fres = {
        0x7FF0000000000000ull, 0x47EFFFFFE0000000ull, 0x47EFFFFFE0000000ull, 0x47EFFFFFE0000000ull,
        0x47EFFFFFE0000000ull, 0x47EFFFFFE0000000ull, 0x3FEFFF0000000000ull, 0x0000000000000000ull,
        0x0000000000000000ull, 0x7FF8000000000001ull, 0x7FFFFFFFFFFFFFFFull, 0x7FF8000000000001ull,
        0x7FFFFFFFFFFFFFFFull, 0xFFF0000000000000ull, 0xC7EFFFFFE0000000ull, 0xC7EFFFFFE0000000ull,
        0xC7EFFFFFE0000000ull, 0xC7EFFFFFE0000000ull, 0xC7EFFFFFE0000000ull, 0xBFEFFF0000000000ull,
        0x8000000000000000ull, 0x8000000000000000ull, 0xFFF8000000000001ull, 0xFFFFFFFFFFFFFFFFull,
        0xFFF8000000000001ull, 0xFFFFFFFFFFFFFFFFull, 0x47DFFF0000000000ull, 0x47CFFF0000000000ull,
        0xC7DFFF0000000000ull, 0xC7CFFF0000000000ull, 0x47DFDBD8E0000000ull, 0x47CFDBD8E0000000ull,
        0xC7DFDBD8E0000000ull, 0xC7CFDBD8E0000000ull, 0x47EFFFFFE0000000ull, 0x47EFFFFFE0000000ull,
        0x47EFFFFFE0000000ull, 0xC7EFFFFFE0000000ull, 0xC7EFFFFFE0000000ull, 0xC7EFFFFFE0000000ull,
        0x47EFFFFFE0000000ull, 0x47EFFFFFE0000000ull, 0x47EFFFFFE0000000ull, 0xC7EFFFFFE0000000ull,
        0xC7EFFFFFE0000000ull, 0xC7EFFFFFE0000000ull, 0x381FFF0000000000ull, 0x0000000000000000ull,
        0xB81FFF0000000000ull, 0x8000000000000000ull, 0x47EFFF0000000000ull, 0x47EFFFFFE0000000ull,
        0xC7EFFF0000000000ull, 0xC7EFFFFFE0000000ull, 0x3FE5550000000000ull, 0x3F50628000000000ull,
        0xBFD5550000000000ull,
    };
    for (size_t i = 0; i < inputs.size(); ++i) {
        const double in = std::bit_cast<double>(inputs[i]);
        const uint64_t gotR = std::bit_cast<uint64_t>(PPC_ApproxRsqrt(in));
        const uint64_t gotF = std::bit_cast<uint64_t>(PPC_ApproxReciprocal(in));
        if (gotR != rsqrte[i]) { std::fprintf(stderr, "frsqrte[%zu] in=%016llX got=%016llX want=%016llX\n", i, (unsigned long long)inputs[i], (unsigned long long)gotR, (unsigned long long)rsqrte[i]); return false; }
        if (gotF != fres[i]) { std::fprintf(stderr, "fres[%zu] in=%016llX got=%016llX want=%016llX\n", i, (unsigned long long)inputs[i], (unsigned long long)gotF, (unsigned long long)fres[i]); return false; }
    }
    // Errore massimo hardware: |x*res-1| < 2^-12.
    for (int k = 1; k <= 20000; ++k) {
        const double x = std::bit_cast<double>((uint64_t)(0x3FF0000000000000ull + (uint64_t)k * 0x0000000100000000ull));
        if (std::fabs(PPC_ApproxReciprocal(x) * x - 1.0) > 0.00025) { std::fprintf(stderr, "fres error bound x=%g\n", x); return false; }
        if (std::fabs(PPC_ApproxRsqrt(x) * std::sqrt(x) - 1.0) > 0.00025) { std::fprintf(stderr, "frsqrte error bound x=%g\n", x); return false; }
    }
    return true;
}

bool CheckValidatorMatrix() {
    using namespace WiiPort;
    struct Case { uint32_t word; bool invalid; const char* name; };
    static constexpr Case cases[] = {
        {0x00000000u, false, "op0 zero = padding/nop"},
        {0x00000001u, true,  "op0 non-zero"},
        {0x0C000000u, false, "twi"},
        {0x1022182Au, false, "ps_add fC=0"},
        {0x1022192Au, true,  "ps_add fC=4 (xo10 esteso non 21)"},
        {0x1022182Bu, false, "ps_add Rc=1 (A-form del decoder)"},
        {0x1022193Au, false, "ps_madd fC=4 (A-form)"},
        {0x10201030u, false, "ps_res rA=0"},
        {0x10211030u, true,  "ps_res rA=1"},
        {0x10002FECu, false, "dcbz_l"},
        {0x10202FECu, true,  "dcbz_l rD=1"},
        {0x10002FEDu, true,  "dcbz_l Rc=1"},
        {0x1023200Cu, false, "psq_lx"},
        {0x1023200Du, true,  "psq_lx Rc=1"},
        {0x1023204Cu, false, "psq_lux"},
        {0x1020204Cu, true,  "psq_lux rA=0"},
        {0x4C00012Cu, false, "isync"},
        {0x4C000064u, false, "rfi"},
        {0x44000002u, false, "sc"},
        {0x4C0007CEu, true,  "op19 XO invalido"},
        {0x7C0004ACu, false, "sync"},
        {0x7C2004ACu, false, "lwsync"},
        {0x7C00046Cu, false, "tlbsync"},
        {0x7C0006ACu, false, "eieio"},
        {0x7C0003ACu, false, "dcbi"},
        {0x7C000006u, true,  "op31 XO invalido"},
        {0x7C2003ACu, true,  "dcbi rD=1"},
        {0x7C00046Du, true,  "tlbsync Rc=1"},
        {0x7C2006ACu, true,  "eieio bit riservato"},
        {0x7FC0242Au, false, "lswx"},
        {0x7FDE24AAu, true,  "lswi con overlap rD=rA"},
        {0x7FC424AAu, false, "lswi valida"},
        {0xEC2200F2u, false, "fmuls"},
        {0xEC201030u, false, "fres"},
        {0xEC211030u, true,  "fres rA=1"},
        {0xEC20102Cu, false, "fsqrts (extra Make Wii Great Again)"},
        {0xEC000000u, true,  "op59 XO invalido"},
        {0xFC22182Au, false, "fadd"},
        {0xFC000001u, true,  "fcmpu bit riservati/Rc"},
        {0xFC200000u, true,  "fcmpu rD riservato"},
        {0xFC821800u, false, "fcmpu cr1"},
        {0xFC821840u, false, "fcmpo cr1"},
        {0xFC20102Cu, false, "fsqrt (extra Make Wii Great Again)"},
        {0xFC201030u, false, "fre (extra Make Wii Great Again)"},
        {0xFC201034u, false, "frsqrte"},
        {0xFCE0004Cu, false, "mtfsb1"},
        {0xFCE0008Cu, false, "mtfsb0"},
        {0xFD000D8Eu, false, "mtfsf"},
        {0xFD010D8Eu, true,  "mtfsf bit16 riservato"},
        {0xFF000D8Eu, true,  "mtfsf bit25 riservato"},
        {0xFC880080u, false, "mcrfs cr1,cr2"},
        {0xFF80110Cu, false, "mtfsfi cr7,imm=1"},
    };
    for (const Case& c : cases) {
        const bool got = PPC_IsInvalidEncoding(c.word);
        if (got != c.invalid) {
            std::fprintf(stderr, "validator[%s] 0x%08X: got %s, want %s\n", c.name, c.word,
                         got ? "invalid" : "valid", c.invalid ? "invalid" : "valid");
            return false;
        }
    }
    return true;
}
} // namespace

int main() {
    using namespace WiiPort;
    if (MouseDpadButtons(0.5f, 0.5f) != 0 ||
        MouseDpadButtons(0.1f, 0.1f) != 0x0009 ||
        MouseDpadButtons(0.9f, 0.9f) != 0x0006 ||
        MouseDpadButtons(0.5f, 0.9f) != 0x0004) return 1;
    if (CountLeadingZeros64(0, 0) != 64 ||
        CountLeadingZeros64(0, 1) != 63 ||
        CountLeadingZeros64(0, 0x80000000u) != 32 ||
        CountLeadingZeros64(1, 0) != 31 ||
        CountLeadingZeros64(0x80000000u, 0) != 0) {
        std::fprintf(stderr, "CountLeadingZeros64 failed\n");
        return 1;
    }

    std::array<uint32_t, 8> words = {
        0x38A00040, 0x4CC63182, 0x2C030000, 0x4182000C,
        0x7C630034, 0x4E800020, 0x7C832378, 0x4E800020
    };
    auto read = [&](uint32_t addr, uint32_t& word) {
        if ((addr & 3) || addr / 4 >= words.size()) return false;
        word = words[addr / 4];
        return true;
    };
    if (!IsIncompleteClz64Call(8, 8, read)) return 1;
    words[1] = 0;
    if (IsIncompleteClz64Call(8, 8, read)) return 1;
    words[1] = 0x4CC63182;
    words[7] = 0;
    if (IsIncompleteClz64Call(8, 8, read)) return 1;
    if (!CheckEstimateTables()) return 1;
    if (!CheckValidatorMatrix()) return 1;
    return 0;
}
