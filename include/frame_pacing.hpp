#pragma once
// Frame pacing guest: se il lavoro CPU host di un frame supera il budget di un frame
// Wii (1/60 s), rallenta il tempo guest (Time Base, timer, DMA) in proporzione cosi'
// il dt guest per frame resta ~16.7 ms invece del clamp a 64 ms che fa esplodere la
// fisica di NFS Undercover. Il tempo CPU del thread di gioco esclude le attese, quindi
// i menu (60 fps, lavoro minimo) restano a scala 1.0.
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

inline double PacingScaleForWork(double workSec) {
    if (!(workSec > kGuestFrameBudgetSec)) return 1.0;
    return std::max(kMinTimeScale, std::min(1.0, kGuestFrameBudgetSec / workSec));
}

class FramePacer {
public:
    void OnPresent() {
        ULONG64 now = 0;
        if (!QueryThreadCycleTime(GetCurrentThread(), &now)) return;
        if (!calibrated_) {
            Calibrate();
            QueryThreadCycleTime(GetCurrentThread(), &lastCycles_);
            return;
        }
        const double workSec = double(now - lastCycles_) / cyclesPerSec_;
        lastCycles_ = now;
        lastWorkSec_ = workSec;
        lastScale_ = PacingScaleForWork(workSec);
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
    double cyclesPerSec_ = 1e9;
    double lastWorkSec_ = 0.0;
    double lastScale_ = 1.0;
};

} // namespace WiiPort
