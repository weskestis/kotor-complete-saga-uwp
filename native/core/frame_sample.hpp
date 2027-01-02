// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "display.hpp"
#include <array>
#include <cstdio>

namespace k1 {
// Sample consecutive successful gameplay presentations with the FPS counter on.
// One short window per mode selection keeps file I/O out of regular play.
struct FrameSample {
    using Time=std::int64_t;
    Time first=0,last=0;
    unsigned count=0;
    bool finished=false;
    std::array<unsigned,768> intervals{};
    void interrupt(){if(!finished){first=last=0;count=0;}}
    void reset(){finished=false;interrupt();}
    bool push(Time now){
        if(finished)return false;
        if(!last||now<=last||now-last>2000000000ll){
            first=last=now;count=0;return false;
        }
        intervals[count++]=static_cast<unsigned>((now-last+500)/1000);
        last=now;
        if(now-first<5000000000ll&&count<intervals.size())return false;
        finished=true;
        std::sort(intervals.begin(),intervals.begin()+count);
        return true;
    }
    unsigned rate() const{
        return finished?static_cast<unsigned>((count*1000000000ll+(last-first)/2)/(last-first)):0;
    }
    unsigned p95() const{return finished?intervals[(count*95-1)/100]:0;}
    unsigned worst() const{return finished?intervals[count-1]:0;}
    void describe(char (&line)[224],const DisplayMode& mode,unsigned refresh,bool precise) const{
        char hz[32]="unknown";
        if(refresh)std::snprintf(hz,sizeof(hz),"%uHz",refresh);
        std::snprintf(line,sizeof(line),
            "Gameplay %up %s safe=%u%% sync=%u target=%u timer=%s frames=%u appFPS=%u refresh=%s p95=%uus max=%uus",
            mode.height,mode.classic?"4:3":"16:9",mode.safe_percent,mode.interval,mode.hz,
            precise?"precise":"standard",count,rate(),hz,p95(),worst());
    }
};
}
