// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <chrono>
#include <cstdint>
#include <thread>

namespace k1video {
// KOTOR requests 60 Hz, independently of the Xbox output refresh rate.
inline constexpr unsigned guestHz = 60;

// Owned by a current guest GL context. Call after the actual swap so any
// time spent waiting for VSync already counts. GDI and SDL events stay free.
class FramePacer {
    using Stamp = std::int64_t;
    static constexpr Stamp second = 1000000000;
    static constexpr Stamp period = second / guestHz;
    static constexpr Stamp slack = 500000; // absorb sub-ms presentation jitter
    Stamp previous = 0;
    Stamp due = 0;
    unsigned remainder = 0;

    void advance() {
        due += period;
        remainder += second % guestHz;
        if (remainder >= guestHz) {
            ++due;
            remainder -= guestHz;
        }
    }
public:
    Stamp delayNs(Stamp now, bool drawable = true) {
        if (!drawable) {
            due = 0;
            return 0;
        }
        // Never make up a slow frame, a load screen or a suspended interval.
        // Retain a small oversleep in the schedule to avoid drift at 60 Hz.
        if (!due || now < previous || now - due > 2000000 || due - now > period + 1) {
            due = now;
            remainder = 0;
        }
        previous = now;
        const Stamp delay = due - now;
        advance();
        return delay > slack ? delay : 0;
    }

    void afterSwap(bool drawable) {
        using namespace std::chrono;
        const auto now = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
        const auto delay = delayNs(now, drawable);
        if (delay > 0) std::this_thread::sleep_for(nanoseconds(delay));
    }
};
}
