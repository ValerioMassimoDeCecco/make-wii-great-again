#pragma once
// Frame pacing guest: se il lavoro CPU host di un frame supera il doppio del
// budget Wii (1/60 s), rallenta il tempo guest (Time Base, timer, DMA) cosi'
// il dt guest per frame resta ~16.7 ms invece del clamp a 64 ms che fa esplodere
// la fisica di NFS Undercover. La soglia a 2x evita di rallentare caricamenti e
// menu normali (15-25 ms). Gli stall lunghi (boot, transizioni) non cambiano la
// scala; il rilascio e' graduale, rapido quando il lavoro torna sotto budget.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include "wii_types.hpp"

namespace WiiPort {

inline constexpr double kGuestFrameBudgetSec = 1.0 / 60.0;
inline constexpr double kMinTimeScale = 0.05;
inline constexpr double kEngageWorkSec = 2.0 * kGuestFrameBudgetSec;
inline constexpr double kStallWorkSec = 0.25;
inline constexpr double kStallWallSec = 0.25;
inline constexpr double kFastReleaseRate = 2.0;
inline constexpr double kSlowReleaseRate = 1.25;

inline double PacingTargetScale(double workSec) {
    if (!(workSec > kEngageWorkSec)) return 1.0;
    return std::max(kMinTimeScale, std::min(1.0, kGuestFrameBudgetSec / workSec));
}

inline double PacingNextScale(double current, double workSec) {
    if (!(workSec >= 0.0)) return current; // NaN o negativo: mantieni la scala attuale
    const double target = PacingTargetScale(workSec);
    if (target <= current) return target;
    const double rate = (workSec <= kGuestFrameBudgetSec) ? kFastReleaseRate : kSlowReleaseRate;
    return std::min(target, current * rate);
}

class FramePacer {
public:
    void OnPresent() {
        ULONG64 now = 0;
        if (!QueryThreadCycleTime(GetCurrentThread(), &now)) return;
        LARGE_INTEGER qf{}, qc{};
        QueryPerformanceFrequency(&qf);
        QueryPerformanceCounter(&qc);
        if (!calibrated_) {
            Calibrate();
            QueryThreadCycleTime(GetCurrentThread(), &lastCycles_);
            lastQpc_ = qc.QuadPart;
            return;
        }
        const double workSec = double(now - lastCycles_) / cyclesPerSec_;
        const double wallSec = double(qc.QuadPart - lastQpc_) / double(qf.QuadPart);
        lastCycles_ = now;
        lastQpc_ = qc.QuadPart;
        lastWorkSec_ = workSec;
        const double current = g_WiiTimeScale.load(std::memory_order_relaxed);
        if (wallSec > kStallWallSec || workSec > kStallWorkSec) {
            lastScale_ = current;
            return;
        }
        lastScale_ = PacingNextScale(current, workSec);
        g_WiiTimeScale.store(lastScale_, std::memory_order_relaxed);
    }

    double lastWorkSec() const { return lastWorkSec_; }
    double lastScale() const { return lastScale_; }

private:
    void Calibrate() {
        LARGE_INTEGER freq{}, q0{}, q1{};
        QueryPerformanceFrequency(&freq);
        ULONG64 start = 0, end = 0;
        QueryThreadCycleTime(GetCurrentThread(), &start);
        QueryPerformanceCounter(&q0);
        const double target = 0.005 * double(freq.QuadPart);
        do {
            QueryPerformanceCounter(&q1);
            QueryThreadCycleTime(GetCurrentThread(), &end);
        } while (double(q1.QuadPart - q0.QuadPart) < target);
        const LONGLONG qd = q1.QuadPart - q0.QuadPart;
        if (qd > 0 && end > start) {
            cyclesPerSec_ = double(end - start) / (double(qd) / double(freq.QuadPart));
        }
        calibrated_ = true;
    }

    bool calibrated_ = false;
    ULONG64 lastCycles_ = 0;
    long long lastQpc_ = 0;
    double cyclesPerSec_ = 1e9;
    double lastWorkSec_ = 0.0;
    double lastScale_ = 1.0;
};

} // namespace WiiPort
