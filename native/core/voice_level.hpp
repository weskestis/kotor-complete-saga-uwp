// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace k1 {
// Only a fallback for a decoded StreamWaves line with no authored LIP
// resource. The same point on the mixer clock must give the same mouth
// pose at 30, 60 or 120 Hz, even after a pause. The triangular window
// anticipates the next sound by 15 ms and suppresses single-sample clicks.
inline float voice_level(const std::vector<std::int16_t>& pcm,unsigned rate,
                         unsigned channels,double elapsed) {
    if(!rate || rate>384000 || !channels || channels>8 || !std::isfinite(elapsed) ||
       elapsed<0 || elapsed>=double(pcm.size()/channels)/rate) return 0;
    const auto frames=pcm.size()/channels;
    const double center=(elapsed+.015)*rate;
    const double half=std::max(1.,.045*rate);
    const auto first=static_cast<std::size_t>(std::max(0.,center-half));
    const auto end=std::min(frames,static_cast<std::size_t>(std::ceil(center+half)));
    double sum=0;
    for(auto frame=first;frame<end;++frame) {
        const auto weight=std::max(0.,1.-std::abs(double(frame)-center)/half);
        for(unsigned c=0;c<channels;++c) {
            const double x=pcm[frame*channels+c];
            sum+=weight*x*x;
        }
    }
    // The PCM is signed 16-bit. Gate quiet ambience and limit peaks.
    const double rms=std::sqrt(sum/(half*channels));
    return static_cast<float>(std::clamp((rms-190.)/4800.,0.,1.));
}
}
