// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "session.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace k1 {
// The follow camera can look through the formation when the party turns,
// changes leaders or arrives together. Intersect the eye-to-leader line
// with a follower's vertical extent, leaving room for the shoulders.
inline float companion_visibility(Position eye, Position focus, Position feet, float height) {
    float dx=focus.x-eye.x,dy=focus.y-eye.y;
    const float distance=std::hypot(dx,dy);
    if(distance<.05f)return 1;
    dx/=distance;dy/=distance;
    const float x=feet.x-eye.x,y=feet.y-eye.y;
    const float along=dx*x+dy*y;
    const float t=std::clamp(along/distance,0.f,1.f);
    const float z=eye.z+t*(focus.z-eye.z);
    const auto side=std::abs(dx*y-dy*x);
    auto ramp=[](float v){
        v=std::clamp(v,0.f,1.f);
        return v*v*(3-2*v);
    };
    const float lateral=ramp((.74f-side)/.43f);
    const float depth=ramp((along+.43f)/.38f)*ramp((distance+.40f-along)/.35f);
    const float vertical=ramp((z-feet.z+.18f)/.38f)*ramp((feet.z+height+.32f-z)/.47f);
    return 1.f-lateral*depth*vertical;
}

// Scope the change to a single draw. Retain the exact opacity of any
// active shield or stealth effect, including when the device is lost.
class PartySightline {
    struct Prior { Instance* pose=nullptr; float opacity=1; bool visible=true; };
    std::array<Prior,3> saved{};
    std::size_t count=0;
public:
    PartySightline()=default;
    PartySightline(const PartySightline&)=delete;
    PartySightline& operator=(const PartySightline&)=delete;
    void apply(Instance& pose,Position eye,Position focus,float height) {
        if(!pose.visible || pose.stunt || count==saved.size())return;
        const float visibility=companion_visibility(eye,focus,pose.origin,height);
        if(visibility>=1.f)return;
        saved[count++]={&pose,pose.field.opacity,pose.visible};
        pose.field.opacity*=visibility;
        pose.visible=pose.field.opacity>.001f;
    }
    void follow(Session& state,Position eye) {
        if(!state.game || state.mini.active())return;
        const auto& g=*state.game;
        if(g.talk.cursor.active || g.restricted || g.story.party.size()<2)return;
        const auto& ids=state.actors;
        auto& mesh=state.geometry;
        auto leader=std::find(ids.begin(),ids.end(),g.leader);
        if(leader==ids.end() || mesh.instances.size()<ids.size())return;
        const auto& main=mesh.instances[static_cast<std::size_t>(leader-ids.begin())];
        if(!main.visible || main.stunt)return;
        auto focus=main.origin;
        focus.z+=model_height(mesh,ids,g.leader)*.68f;
        for(auto id:g.story.party) {
            if(id==g.leader)continue;
            auto slot=std::find(ids.begin(),ids.end(),id);
            if(slot==ids.end())continue;
            auto& pose=mesh.instances[static_cast<std::size_t>(slot-ids.begin())];
            apply(pose,eye,focus,model_height(mesh,ids,id));
        }
    }
    ~PartySightline(){
        while(count){
            auto& prev=saved[--count];
            prev.pose->field.opacity=prev.opacity;
            prev.pose->visible=prev.visible;
        }
    }
};
} // namespace k1
