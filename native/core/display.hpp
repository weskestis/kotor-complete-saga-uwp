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
    bool conservative() const {return width==1920&&hz==60&&interval==1;}
    static void safe_mode(Profile& p) {
        while(p.value(Profile::Resolution))p.adjust(Profile::Resolution,-1);
        if(p.value(Profile::FrameLimit))p.adjust(Profile::FrameLimit,-1);
        if(!p.value(Profile::VSync))p.adjust(Profile::VSync,1);
    }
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
// Some Xbox modes do not return swap-chain statistics. Never substitute
// the requested rate, app rate or nominal TV capability in their place.
struct RefreshMeter {
    std::int64_t ticks=0;
    std::uint32_t refreshes=0;
    unsigned hz=0;
    void sample(std::int64_t qpc,std::uint32_t refresh,std::int64_t frequency) {
        if(qpc<=0||frequency<=0){*this={};return;}
        const auto before=ticks;
        const auto count=refresh-refreshes;
        ticks=qpc;refreshes=refresh;hz=0;
        if(before<=0||qpc<=before||!count)return;
        const double seconds=double(qpc-before)/double(frequency);
        if(seconds<.5||seconds>2.5)return;
        const double measured=count/seconds;
        if(measured>=15&&measured<=500)hz=static_cast<unsigned>(measured+.5);
    }
};
}
