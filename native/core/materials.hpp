// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "animation.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

// Portable preparation of original MDL point lights and particle geometry.
// Both the renderer and the host-only verification build use these helpers.
namespace k1::materials {
inline Position add(Position a,Position b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Position sub(Position a,Position b) {return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Position mul(Position a,float f) {return {a.x*f,a.y*f,a.z*f};}
inline float dot(Position a,Position b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Position unit(Position a) {return mul(a,1.f/std::sqrt(std::max(1.e-10f,dot(a,a))));}
inline Position mix(Position a,Position b,float t) {return add(mul(a,1-t),mul(b,t));}

struct Lamp {
    Position position{};
    float inverseRadius2=0;
    Position color{};
    float strength=0;
};
using Illumination=std::array<Lamp,2>;
inline Illumination lighting(const std::vector<PointLight>& lights,Position center) {
    Illumination found{};
    float priority[2]={};
    for(const auto& light:lights) {
        const auto delta=sub(light.origin,center);
        const float r2=light.radius*light.radius,d2=dot(delta,delta);
        if(d2>=r2) continue;
        const float intensity=std::max(light.color.x,std::max(light.color.y,light.color.z));
        const float falloff=1.f-d2/r2,weight=light.brightness*falloff*falloff*intensity;
        if(weight<=priority[1]) continue;
        unsigned slot=1;
        if(weight>priority[0]) {
            found[1]=found[0];priority[1]=priority[0];
            slot=0;
        }
        found[slot]={light.origin,1.f/r2,light.color,light.brightness};
        priority[slot]=weight;
    }
    return found;
}

// Project toward the principal overhead light. Short-range sources change
// across a doorway, so use a fixed ceiling direction indoors. Snap the
// projected center to texels to keep stationary shadows still as we pan.
struct ShadowArea {
    static constexpr unsigned resolution=1024;
    static constexpr float extent=12.f;
    Position center{},slope{-.42f,-.25f,1};
    bool contains(Position p,float margin) const {
        return std::abs(p.x-p.z*slope.x-center.x)<extent+margin &&
               std::abs(p.y-p.z*slope.y-center.y)<extent+margin &&
               std::abs(p.z-center.z)<16.f+margin;
    }
};
inline ShadowArea shadow_area(const std::vector<PointLight>& lights,Position eye,Position forward) {
    ShadowArea area;
    float best=0;
    for(const auto& lamp:lights) {
        if(!lamp.shadow || lamp.radius<40 || lamp.brightness<=0 || lamp.origin.z<std::max(12.f,eye.z+12)) continue;
        const float weight=lamp.radius*lamp.brightness*dot(lamp.color,lamp.color);
        if(weight<=best) continue;
        best=weight;
        const float scale=1.f/std::max(lamp.origin.z,.65f*std::hypot(lamp.origin.x,lamp.origin.y));
        area.slope={lamp.origin.x*scale,lamp.origin.y*scale,1};
    }
    constexpr float unit=ShadowArea::resolution/(2.f*ShadowArea::extent);
    const auto projected=sub(add(eye,mul(forward,6)),mul(area.slope,eye.z));
    area.center={std::round(projected.x*unit)/unit,std::round(projected.y*unit)/unit,eye.z};
    return area;
}

struct Vertex {
    Position position;
    Surface surface;
    Influence color{}; // Sprites reuse the four weight floats as RGBA.
    Vertex(Position point,const Surface& attrs):position(point),surface(attrs) {
        color.weights={attrs.normal.x,attrs.normal.y,attrs.normal.z,attrs.lightU};
    }
};
struct Batch {
    const std::string* texture;
    bool additive;
    std::size_t first,count;
};
struct Particles {
    static constexpr unsigned limit=4096*6;
    std::vector<Vertex> vertices;
    std::vector<Batch> draws;
    std::vector<std::pair<float,std::size_t>> queue;

    void draw(const std::vector<Emitter>& effects,const std::vector<Instance>& poses,
              Position eye,Position right,Position up,Position forward,float time,float farClip=750.f) {
        vertices.clear();draws.clear();queue.clear();
        right=unit(right);up=unit(up);
        for(const auto& pose:poses) for(const auto& fx:pose.bursts) {
            if(vertices.size()>=limit || fx.alpha<=0 || fx.size<=0) continue;
            const auto center=mul(add(fx.start,fx.end),.5f);
            const auto axis=mul(sub(fx.end,fx.start),.5f);
            const float radius=fx.size*.5f;
            auto dx=mul(right,radius),dy=mul(up,radius);
            if(dot(axis,axis)>1.e-6f) {
                const auto side=sub(mul(right,dot(axis,up)),mul(up,dot(axis,right)));
                if(dot(side,side)>1.e-7f) {
                    dx=mul(unit(side),radius);
                    dy=axis;
                }
            }
            draws.push_back({&fx.texture,fx.additive,vertices.size(),6});
            quad(center,dx,dy,fx.color,fx.alpha,fx.columns,fx.rows,fx.frame);
        }
        for(std::size_t i=0;i<effects.size();++i) {
            const auto& p=effects[i];
            Position center=p.origin;
            if(p.object>=0) {
                const auto slot=std::size_t(p.object);
                if(slot>=poses.size() || !poses[slot].visible || poses[slot].clip=="off") continue;
                center=place(poses[slot],center);
            }
            const float depth=dot(forward,sub(center,eye));
            if(depth< -40.f || depth>farClip+40.f || p.life<=0 || (!p.single && p.rate<=0)) continue;
            queue.emplace_back(-depth,i);
        }
        std::sort(queue.begin(),queue.end());
        for(auto item:queue) {
            const auto& p=effects[item.second];
            const auto begin=vertices.size();
            // Evaluate the current generation directly. Pauses, camera cuts
            // and skipped frames cannot leave a backlog of births to process.
            const float rate=p.single ? 1.f/p.life : std::max(.01f,p.rate);
            const float now=std::fmod(std::max(0.f,time),65536.f)*rate;
            const float phase=now-std::floor(now);
            const auto count=std::min(128u,static_cast<unsigned>(std::ceil(rate*p.life)));
            for(unsigned j=0;j<count && vertices.size()<limit;++j) {
                const float age=(float(j)+phase)/rate;
                if(age>=p.life) continue;
                unsigned seed=(static_cast<unsigned>(item.second)+1u)*2246822519u;
                seed^=(static_cast<unsigned>(now)-j)*3266489917u;
                spawn(p,poses,seed,age,right,up);
            }
            if(vertices.size()>begin) draws.push_back({&p.texture,p.additive,begin,vertices.size()-begin});
            if(vertices.size()>=limit) break;
        }
    }
private:
    static Position place(const Instance& pose,Position p) {
        const float s=std::sin(pose.yaw),c=std::cos(pose.yaw);
        if(pose.roll!=0 || pose.pitch!=0) {
            const auto cr=std::cos(pose.roll),sr=std::sin(pose.roll);
            const auto cp=std::cos(pose.pitch),sp=std::sin(pose.pitch);
            const float z=cr*p.z+sr*p.x;
            p={cr*p.x-sr*p.z,cp*p.y-sp*z,sp*p.y+cp*z};
        }
        return {pose.origin.x+c*p.x+s*p.y,pose.origin.y+c*p.y-s*p.x,pose.origin.z+p.z+pose.lift};
    }
    void spawn(const Emitter& e,const std::vector<Instance>& poses,unsigned seed,float age,
               Position right,Position up) {
        auto random=[&]() {
            seed=1664525u*seed+1013904223u;
            return float(seed>>8)*(1.f/16777216.f);
        };
        const auto fraction=age/e.life;
        const bool late=fraction>=e.middle;
        const auto& a=late ? e.mid : e.start;
        const auto& b=late ? e.end : e.mid;
        const float t=late ? (fraction-e.middle)/std::max(.00001f,1-e.middle) :
                             fraction/std::max(.00001f,e.middle);
        const float size=.5f*std::clamp(a.size+(b.size-a.size)*t,0.f,500.f);
        const float alpha=std::clamp(a.alpha+(b.alpha-a.alpha)*t,0.f,1.f);
        if(size<=0 || alpha<=0) return;
        const auto color=mix(a.color,b.color,t);
        const float x=(random()-.5f)*e.width,y=(random()-.5f)*e.height;
        const float ax=(random()-.5f)*e.spread,ay=(random()-.5f)*e.spread;
        const float speed=e.velocity+e.randomVelocity*random();
        auto v=mul(add(add(mul(e.x,std::sin(ax)),mul(e.y,std::sin(ay))),
                       mul(e.z,std::cos(ax)*std::cos(ay))),speed);
        auto center=add(add(e.origin,add(mul(e.x,x),mul(e.y,y))),mul(v,age));
        center.z-=.5f*e.gravity*age*age;
        v.z-=e.gravity*age;
        if(e.object>=0) {
            const auto& pose=poses[std::size_t(e.object)];
            center=place(pose,center);
            v=sub(place(pose,v),place(pose,{}));
        }
        if(e.upright) {
            right=unit({right.x,right.y,0});
            up={0,0,1};
        }
        const float angle=age*e.spin,c=std::cos(angle),s=std::sin(angle);
        auto dx=add(mul(right,c*size),mul(up,s*size));
        auto dy=add(mul(right,-s*size),mul(up,c*size));
        if(e.blur>0) {
            const float vx=dot(v,right),vy=dot(v,up);
            if(vx*vx+vy*vy>1.e-5f) {
                dx=mul(unit(add(mul(right,vy),mul(up,-vx))),size);
                dy=mul(unit(add(mul(right,vx),mul(up,vy))),size+.5f*e.blur*std::hypot(vx,vy));
            }
        }
        const auto last=std::max(e.first,e.last);
        unsigned frame=e.first;
        if(e.fps>0) frame+=static_cast<unsigned>(fraction*float(last-e.first+1));
        frame=std::min(frame,last);
        quad(center,dx,dy,color,alpha,e.columns,e.rows,frame);
    }
    void quad(Position center,Position dx,Position dy,Position color,float alpha,
              unsigned columns,unsigned rowCount,unsigned frame) {
        const auto cols=std::max(columns,1u),rows=std::max(rowCount,1u);
        const float du=1.f/float(cols),dv=1.f/float(rows);
        const float u=float(frame%cols)*du,w=1.f-float(frame/cols+1)*dv;
        const Vertex bl{sub(sub(center,dx),dy),{color,u,w,alpha,0}};
        const Vertex br{sub(add(center,dx),dy),{color,u+du,w,alpha,0}};
        const Vertex tr{add(add(center,dx),dy),{color,u+du,w+dv,alpha,0}};
        const Vertex tl{add(sub(center,dx),dy),{color,u,w+dv,alpha,0}};
        vertices.insert(vertices.end(),{bl,br,tr,bl,tr,tl});
    }
};
} // namespace k1::materials
