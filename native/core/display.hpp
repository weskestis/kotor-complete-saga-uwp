// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "profile.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace k1 {
struct DisplayMode {
    unsigned width=1920,height=1080,hz=60,interval=1;
    bool counter=false,classic=false;
    unsigned safe_percent=100;
    static DisplayMode from(const Profile& p) {
        const unsigned widths[]={1280,1920,2560,3840};
        auto w=widths[p.value(Profile::Resolution)];
        return {w,w/16*9,p.value(Profile::FrameLimit)?120u:60u,
                p.value(Profile::VSync)?1u:0u,p.value(Profile::FrameCounter)!=0,
                p.value(Profile::AspectRatio)!=0,100u-5u*p.value(Profile::SafeArea)};
    }
    float ui_dpi() const {return width/20.f;}
    bool conservative() const {return width==1920&&hz==60&&interval==1;}
    static void safe_mode(Profile& p) {
        while(p.value(Profile::Resolution)>1)p.adjust(Profile::Resolution,-1);
        if(!p.value(Profile::Resolution))p.adjust(Profile::Resolution,1);
        if(p.value(Profile::FrameLimit))p.adjust(Profile::FrameLimit,-1);
        if(!p.value(Profile::VSync))p.adjust(Profile::VSync,1);
    }
};
// Logical units before the render target DPI. A single uniform transform
// covers text, bitmaps, clipping rectangles and controls, including pause.
// A centered 4:3 gate keeps the same vertical field of view as widescreen.
struct UiViewport {
    static constexpr float width=1920, height=1080;
    float inset=0,scale=1;
    explicit UiViewport(const DisplayMode& mode):
        inset(mode.classic?240.f:0.f),
        scale((1.f-2*inset/width)*mode.safe_percent*.01f) {}
    float x(float u) const {return width*.5f+(u-width*.5f)*scale;}
    float y(float v) const {return height*.5f+(v-height*.5f)*scale;}
    float content_width() const {return width-2*inset;}
    float aspect() const {return content_width()/height;}
    // Leave room for animated poses, the prompt and the bottom TV margin.
    // Scale the projection about its optical center, just like the UI.
    float preview_fov(float degrees) const {
        return 2*std::atan(std::tan(degrees*.00872664626f)/(scale*.88f))*57.2957795f;
    }
    struct Rect {float left,top,right,bottom;};
    Rect movie(unsigned w,unsigned h) const {
        if(!w||!h)return {};
        const float factor=std::min(content_width()/w,height/h);
        const float dx=(width-w*factor)*.5f,dy=(height-h*factor)*.5f;
        return {dx,dy,width-dx,height-dy};
    }
    // The 3D image is independent of the TV margin. Convert the projected
    // position back to the UI canvas before drawing its targeting brackets.
    bool project(float horizontal,float vertical,float depth,float fov,float roll,
                 float lensShift,float& u,float& v) const {
        if(!(depth>.05f))return false;
        const float focal=height*.5f/(depth*std::tan(std::clamp(fov,1.f,160.f)*.00872664626f));
        const float c=std::cos(roll),s=std::sin(roll);
        u=width*.5f+(focal*(horizontal*c+vertical*s)+width*.5f*lensShift)/scale;
        v=height*.5f-focal*(vertical*c-horizontal*s)/scale;
        return x(u)>inset+26*scale&&x(u)<width-inset-26*scale&&
               y(v)>26*scale&&y(v)<height-26*scale;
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
