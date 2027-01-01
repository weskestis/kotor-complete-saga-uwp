// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "profile.hpp"
#include <cstdint>
namespace k1 {
struct DisplayMode {
    unsigned width=1920,height=1080,hz=60,interval=1;
    bool counter=false;
    static DisplayMode from(const Profile& p) {
        const unsigned widths[]={1920,2560,3840};
        auto w=widths[p.value(Profile::Resolution)];
        return {w,w/16*9,p.value(Profile::FrameLimit)?120u:60u,
                p.value(Profile::VSync)?1u:0u,p.value(Profile::FrameCounter)!=0};
    }
    float ui_dpi() const {return width/20.f;}
};
// Advance from the previous deadline to avoid drift. Never simulate missed
// frames after a movie, a loading pause, controller reconnect or suspend.
struct FramePacer {
    using Time=std::int64_t;
    Time goal=0;
    unsigned rate=0;
    Time schedule(Time now,unsigned hz) {
        const Time step=1000000000ll/hz;
        if(!goal||rate!=hz||now>=goal+step||now<goal-step)goal=now;
        const auto at=goal>now?goal:now;
        goal+=step;
        rate=hz;
        return at;
    }
};
// Measures completed application frames only. A display may repeat or discard
// frames, so this is never presented as the refresh rate of the connected TV.
struct FrameMeter {
    std::int64_t start=0;
    unsigned frames=0,rate=0;
    void sample(std::int64_t now) {
        auto delta=now-start;
        if(!start||delta<0||delta>2000000000ll){start=now;frames=rate=0;return;}
        ++frames;
        if(delta>=1000000000ll){
            rate=static_cast<unsigned>((frames*1000000000ll+delta/2)/delta);
            frames=0;start=now;
        }
    }
};
}
