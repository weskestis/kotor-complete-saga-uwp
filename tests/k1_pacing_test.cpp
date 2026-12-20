// SPDX-License-Identifier: GPL-2.0-or-later
#include "../pc/k1_pacing.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
using Ns = std::int64_t;
constexpr Ns sec = 1000000000;
using k1video::FramePacer;
static void simulate(double hz, Ns late = 0) {
    FramePacer pacer;
    Ns now = 0;
    assert(pacer.delayNs(now)==0);
    constexpr int samples = 36000;
    int delayed = 0;
    for (int i=1;i<=samples;++i) {
        // Cumulative integer endpoints preserve the fractional frame period.
        now += Ns(i*sec/hz)-Ns((i-1)*sec/hz);
        const Ns delay = pacer.delayNs(now);
        assert(delay>=0 && delay<=16666667);
        if (hz <= 60) assert(delay==0);
        if (delay) {now+=delay+late; ++delayed;}
    }
    const double actual = double(samples*sec)/now;
    assert(std::abs(actual-(hz>60 ? 60 : hz))<0.001);
    std::cout << hz << " Hz to " << actual << " FPS, delayed " << delayed
              << " frames, timer oversleep " << late << " ns\n";
}
int main() {
    static_assert(k1video::guestHz==60);
    for (const double hz:{1.,5.,15.,24.,30.,45.,50.,59.94,60.,60.1,72.,90.,120.,144.,240.,1000.})
        simulate(hz);
    simulate(120,750000);
    FramePacer p;
    assert(p.delayNs(0)==0);
    for (Ns i=1;i<10000;++i) {
        const Ns t = i*sec/60 + (i%2 ? 250000 : -250000);
        assert(p.delayNs(t)==0);
    }
    assert(p.delayNs(180*sec)==0);  // suspend
    assert(p.delayNs(180*sec+1000000)>15000000);
    assert(p.delayNs(180*sec+2000000,false)==0); // hidden helper window
    assert(p.delayNs(180*sec+3000000)==0); // visible again
    assert(p.delayNs(5)==0); // backwards clock
    assert(p.delayNs(5+sec/60)==0);
    assert(p.delayNs(500000000)==0); // slow frame
    assert(p.delayNs(501000000)>15000000);
    std::cout<<"60 Hz guest, display jitter, suspend, resize, reset and slow frames passed\n";
}
