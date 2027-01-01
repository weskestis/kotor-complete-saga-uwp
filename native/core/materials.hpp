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

// Bind-space boxes for only the joints influencing a skinned draw. Each
// weighted vertex lies in the convex hull of the transformed boxes. This
// remains true when a stunt carries the actor far from its placed origin.
class SkinBounds {
    struct Range {
        Position low{},high{};
        void include(Position p) {
            low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
            high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
        }
    };
    struct Box { Position center,half; std::uint16_t joint; };
    std::vector<Box> boxes;
public:
    void build(const Geometry& mesh,const Section& part,const Geometry::Rig& rig) {
        boxes.clear();
        if(!rig.motion || !part.count || std::size_t(part.start)+part.count>mesh.indices.size())return;
        const auto& weights=rig.motion->influences();
        std::vector<Range> ranges(rig.motion->count());
        std::vector<unsigned char> used(ranges.size());
        for(std::size_t i=part.start;i<std::size_t(part.start)+part.count;++i) {
            const auto vertex=mesh.indices[i];
            const auto local=vertex-rig.first;
            if(local>=weights.size() || vertex>=mesh.vertices.size()) {boxes.clear();return;}
            const auto& link=weights[local];
            const auto point=mesh.vertices[vertex];
            for(unsigned k=0;k<4;++k) {
                if(link.weights[k]<=0) continue;
                const auto joint=link.nodes[k];
                if(joint>=ranges.size()) return;
                if(!used[joint]) {
                    used[joint]=1;
                    ranges[joint]={point,point};
                } else ranges[joint].include(point);
            }
        }
        // Store center and half extents so a sampled bone needs only
        // one matrix transform and an absolute rotation for its box.
        for(std::size_t i=0;i<ranges.size();++i) if(used[i]) {
            const auto& range=ranges[i];
            const auto middle=mul(add(range.low,range.high),.5f);
            boxes.push_back({middle,sub(range.high,middle),static_cast<std::uint16_t>(i)});
        }
    }
    bool sample(const Bone* palette,Position& center,float& radius) const {
        if(boxes.empty() || !palette)return false;
        Range combined;
        bool first=true;
        for(const auto& box:boxes) {
            const auto& pose=palette[box.joint];
            const auto middle=pose.point(box.center);
            const auto extent=[&](const float* row){
                return std::abs(row[0])*box.half.x+std::abs(row[1])*box.half.y+std::abs(row[2])*box.half.z;
            };
            const Position reach{extent(pose.m[0]),extent(pose.m[1]),extent(pose.m[2])};
            const auto lo=sub(middle,reach),hi=add(middle,reach);
            if(first){combined={lo,hi};first=false;}
            else {combined.include(lo);combined.include(hi);}
        }
        center=mul(add(combined.low,combined.high),.5f);
        const auto half=sub(combined.high,center);
        radius=std::sqrt(dot(half,half))+.002f;
        return true;
    }
};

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

    void finish(const std::string& texture,bool additive,std::size_t begin) {
        const auto size=vertices.size()-begin;
        if(!size) return;
        // Preserve alpha order while combining adjacent lightning segments,
        // saber spans, spark clusters and repeated scene emitters.
        if(!draws.empty()) {
            auto& last=draws.back();
            if(last.first+last.count==begin && last.additive==additive && *last.texture==texture) {
                last.count+=size;
                return;
            }
        }
        draws.push_back({&texture,additive,begin,size});
    }

    void foliage(const Grass& grass,Position eye,Position right,Position forward,float time) {
        vertices.clear();draws.clear();queue.clear();
        constexpr float range=24.f;
        const float fov=std::sqrt(dot(right,right));
        right=unit({right.x,right.y,0});
        // Cells are 8 x 8 metres. Visit nearer cells first so even an
        // unusually dense field has a bounded, stable draw cost.
        for(std::size_t i=0;i<grass.patches.size();++i) {
            const auto& patch=grass.patches[i];
            const float x=patch.x-eye.x,y=patch.y-eye.y,d2=x*x+y*y;
            if(d2<(range+6)*(range+6)) queue.emplace_back(d2,i);
        }
        std::sort(queue.begin(),queue.end());
        for(const auto& item:queue) {
            const auto& patch=grass.patches[item.second];
            for(const auto& site:patch.sites) {
                auto delta=sub(site.base,eye);
                const float depth=dot(delta,forward),d2=dot(delta,delta);
                if(d2>=range*range || depth<-.5f || std::abs(dot(delta,right))>fov*depth+grass.size) continue;
                const float fade=std::min(1.f,(range-std::sqrt(d2))*.25f);
                const float height=grass.size*fade;
                const auto half=mul(right,.5f*grass.size);
                auto bottom=site.base;
                bottom.z-=.045f*grass.size;
                const float wave=std::sin(site.base.x*1.3f+site.base.y*.65f+time*2.6f);
                const auto top=add(bottom,{wave*height*.064f*grass.wind,0,height});
                const float u=.5f*float(site.quadrant&1u)+.003f;
                const float v=.5f*float(site.quadrant>>1)+.003f;
                const Vertex bl{sub(bottom,half),{{0,0,1},u,v,0,0}};
                const Vertex br{add(bottom,half),{{0,0,1},u+.494f,v,0,0}};
                const Vertex tr{add(top,half),{{0,0,1},u+.494f,v+.494f,0,0}};
                const Vertex tl{sub(top,half),{{0,0,1},u,v+.494f,0,0}};
                vertices.insert(vertices.end(),{bl,br,tr,bl,tr,tl});
                if(vertices.size()>=limit)return;
            }
        }
    }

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
            const auto first=vertices.size();
            quad(center,dx,dy,fx.color,fx.alpha,fx.columns,fx.rows,fx.frame);
            finish(fx.texture,fx.additive,first);
        }
        for(std::size_t i=0;i<effects.size();++i) {
            const auto& p=effects[i];
            Position center=p.origin;
            if(p.activation && (p.object<0 || p.activation->empty())) continue;
            if(p.object>=0) {
                const auto slot=std::size_t(p.object);
                if(slot>=poses.size() || !poses[slot].visible || poses[slot].clip=="off") continue;
                if(p.activation && poses[slot].clip!="activate") continue;
                center=place(poses[slot],center);
            }
            const float depth=dot(forward,sub(center,eye));
            if(depth< -40.f || depth>farClip+40.f || p.life<=0 || (!p.activation && !p.single && p.rate<=0)) continue;
            queue.emplace_back(-depth,i);
        }
        std::sort(queue.begin(),queue.end());
        for(auto item:queue) {
            const auto& p=effects[item.second];
            const auto begin=vertices.size();
            if(p.activation) {
                const auto& births=*p.activation;
                const float t=poses[std::size_t(p.object)].clipTime;
                auto live=std::upper_bound(births.begin(),births.end(),t-p.life,
                    [](float cutoff,const auto& birth){return cutoff<birth.time;});
                // A gas mine can fill the whole screen with hundreds of
                // overlapping 6 m smoke cards. Bound fill cost by grouping
                // large sprites. Use fixed birth indices so changing camera
                // distance or frame time never swaps particles mid-flight.
                const auto size=std::max({p.start.size,p.mid.size,p.end.size});
                const auto budget=size>=2.f ? unsigned(std::clamp(128.f/(size*size),8.f,32.f)) : 128u;
                const auto count=static_cast<unsigned>(births.size());
                const auto stride=size>=2.f ? std::max(1u,(count+budget-1)/budget) : 1u;
                for(unsigned emitted=0;emitted<128 && live!=births.end() && live->time<=t && vertices.size()<limit;++live) {
                    const auto index=static_cast<unsigned>(live-births.begin());
                    if(index%stride) continue;
                    ++emitted;
                    const auto seed=(static_cast<unsigned>(item.second)+1u)*2246822519u^(index*3266489917u);
                    spawn(p,poses,seed,t-live->time,right,up,live->width,live->height,std::min(stride,count-index));
                }
                finish(p.texture,p.additive,begin);
                if(vertices.size()>=limit) break;
                continue;
            }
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
                spawn(p,poses,seed,age,right,up,p.width,p.height);
            }
            finish(p.texture,p.additive,begin);
            if(vertices.size()>=limit) break;
        }
    }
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
private:
    void spawn(const Emitter& e,const std::vector<Instance>& poses,unsigned seed,float age,
               Position right,Position up,float width,float height,unsigned copies=1) {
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
        float alpha=std::clamp(a.alpha+(b.alpha-a.alpha)*t,0.f,1.f);
        if(size<=0 || alpha<=0) return;
        if(copies>1) alpha=e.additive ? std::min(1.f,alpha*float(copies)) : 1.f-std::pow(1.f-alpha,float(copies));
        const auto color=mix(a.color,b.color,t);
        const float x=(random()-.5f)*width,y=(random()-.5f)*height;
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
        const unsigned frames=std::max(e.first,e.last)-e.first+1;
        const unsigned frame=e.first+(e.fps>0?static_cast<unsigned>(age*e.fps)%frames:0);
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

// K1 uses several intersecting planes for a single blade. Track the
// centerline of each distinct blade once, using its actual skinning matrix.
// This keeps a double saber's two ends separate as the hilt spins.
class WeaponEffects {
    struct Span {Position hilt{},tip{};float at=0;};
    struct Blade {
        std::size_t actor=0,node=0;
        std::string texture;
        Position tint{};
        Span bind;
        std::array<Span,8> previous{};
        unsigned count=0;
    };
    std::vector<Blade> blades;

    static Position tint(const Texture& t) {
        // Sample near the core of the original color texture. The halo
        // follows texture replacements as well as the PC crystal variants.
        if(!t.width || !t.height) return {1,1,1};
        const auto x=t.width/2,y=t.height/2;
        Position c;
        if(t.format==PixelFormat::RGBA) {
            const auto at=std::size_t(y)*t.pitch(t.width)+4*x;
            if(at+3>t.pixels.size()) return {1,1,1};
            c={t.pixels[at]/255.f,t.pixels[at+1]/255.f,t.pixels[at+2]/255.f};
        } else {
            const auto stride=t.format==PixelFormat::BC1?8u:16u;
            const auto at=std::size_t(y/4)*t.pitch(t.width)+stride*(x/4+1)-8;
            if(at+2>t.pixels.size()) return {1,1,1};
            const auto rgb=t.pixels[at]+256u*t.pixels[at+1];
            c={float(rgb>>11)/31.f,float((rgb>>5)&63u)/63.f,float(rgb&31u)/31.f};
        }
        return {c.x*c.x*c.x,c.y*c.y*c.y,c.z*c.z*c.z};
    }
public:
    std::size_t count() const {return blades.size();}
    void load(const Geometry& mesh) {
        blades.clear();
        for(const auto& part:mesh.sections) {
            if(part.object<0 || part.base.compare(0,8,"w_lsabre")!=0 || part.count!=36 ||
               std::size_t(part.start)+part.count>mesh.indices.size()) continue;
            const auto actor=std::size_t(part.object);
            const auto texture=mesh.textures.find(part.base);
            if(actor>=mesh.rigs.size() || !mesh.rigs[actor].motion ||
               part.joint.node>=mesh.rigs[actor].motion->count() || texture==mesh.textures.end()) continue;
            Span axis;
            bool base=false,tip=false;
            for(unsigned i=0;i<part.count && !(base&&tip);++i) {
                const auto index=mesh.indices[part.start+i];
                if(index>=mesh.surfaces.size() || index>=mesh.vertices.size()) break;
                const auto& uv=mesh.surfaces[index];
                if(std::abs(uv.u-.5f)>.002f) continue;
                if(uv.v<.002f){base=true;axis.hilt=mesh.vertices[index];}
                if(uv.v>.998f){tip=true;axis.tip=mesh.vertices[index];}
            }
            if(!base || !tip) continue;
            auto same=[&](const Blade& b){
                if(actor!=b.actor) return false;
                const auto u=sub(axis.hilt,b.bind.hilt),v=sub(axis.tip,b.bind.tip);
                return dot(u,u)+dot(v,v)<.0001f;
            };
            if(std::none_of(blades.begin(),blades.end(),same))
                blades.push_back({actor,part.joint.node,part.base,tint(texture->second),axis});
        }
    }

    Illumination sample(const std::vector<Instance>& poses,const std::vector<unsigned char>& visible,
                        const std::vector<unsigned>& offsets,const std::vector<Bone>& rows,
                        Position eye,float time) {
        Illumination output{};
        std::array<float,2> ranks{};
        auto shine=[&](Position p,Position color,float range,float intensity){
            auto delta=sub(p,eye);
            const float rank=intensity/(4.f+dot(delta,delta));
            if(rank<=ranks[1]) return;
            unsigned slot=1;
            if(rank>ranks[0]){
                ranks[1]=ranks[0];output[1]=output[0];slot=0;
            }
            output[slot]={p,1.f/(range*range),color,intensity};
            ranks[slot]=rank;
        };
        for(auto& blade:blades) {
            const auto id=blade.actor;
            auto& n=blade.count;
            if(id>=poses.size() || poses[id].hideHands || id>=visible.size() || !visible[id] || id>=offsets.size() ||
               !offsets[id] || offsets[id]-1+blade.node>=rows.size()) {n=0;continue;}
            const auto& joint=rows[offsets[id]-1+blade.node];
            auto place=[&](Position p){return Particles::place(poses[id],joint.point(p));};
            Span current{place(blade.bind.hilt),place(blade.bind.tip),time};
            const auto span=sub(current.tip,current.hilt);
            const auto length=std::sqrt(dot(span,span));
            if(length<.05f || poses[id].weaponClip=="off") {n=0;continue;}
            shine(mix(current.hilt,current.tip,.4f),blade.tint,2.1f,.95f*std::min(length,1.f));
            auto& history=blade.previous;
            if(n) {
                const auto move=sub(current.hilt,history[0].hilt);
                if(time<history[0].at || dot(move,move)>1.44f)n=0;
            }
            while(n && time-history[n-1].at>.088f)--n;
            if(n && time==history[0].at){history[0]=current;continue;}
            n=std::min(n+1,unsigned(history.size()));
            for(auto i=n-1;i>0;--i)history[i]=history[i-1];
            history[0]=current;
        }
        for(const auto& pose:poses) for(const auto& fx:pose.bursts) {
            if(fx.texture=="fx_laser_01") shine(fx.end,fx.color,1.45f,.9f*fx.alpha);
            else if(fx.texture=="fx_flare01") shine(fx.end,fx.color,1.8f,1.15f*fx.alpha);
        }
        return output;
    }

    void trails(Particles& stream) const {
        for(const auto& blade:blades) {
            const auto first=stream.vertices.size();
            const auto& history=blade.previous;
            for(unsigned i=1;i<blade.count && stream.vertices.size()+6<=stream.limit;++i) {
                const auto& a=history[i-1];
                const auto& b=history[i];
                const auto turn=sub(sub(b.tip,b.hilt),sub(a.tip,a.hilt));
                const float speed=std::sqrt(dot(turn,turn))/std::max(.001f,a.at-b.at);
                if(speed<1.3f) continue;
                const float alpha=.55f*std::clamp((speed-1.3f)/6.f,0.f,1.f);
                auto vertex=[&](const Span& span,bool tip){
                    const float t=(history[0].at-span.at)/.088f;
                    return Vertex{tip?span.tip:span.hilt,{{1,1,1},.545f+.25f*t,tip?.97f:.04f,
                                  alpha*(1.f-t),0}};
                };
                const auto a0=vertex(a,false),a1=vertex(a,true),b0=vertex(b,false),b1=vertex(b,true);
                stream.vertices.insert(stream.vertices.end(),{a0,b0,b1,a0,b1,a1});
            }
            stream.finish(blade.texture,true,first);
        }
    }
};
} // namespace k1::materials
