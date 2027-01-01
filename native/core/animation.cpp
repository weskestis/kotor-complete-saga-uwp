// SPDX-License-Identifier: GPL-3.0-or-later
// PC Odyssey animation controls and model-local skinning. File-layout
// cross-checks: reone MdlMdxReader and ClipPlayer (GPL-3.0-or-later).
#include "animation.hpp"
#include "resources.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace k1 {
namespace motion {
using Bytes=std::vector<std::uint8_t>;
using Size=std::size_t;
using U=std::uint32_t;
using V=Position;
constexpr Size absent=~Size(0);
void need(bool ok,const char* why) { if(!ok) throw std::runtime_error(why); }
std::string lower(std::string s) {
    for(auto& c:s) if(c>='A' && c<='Z') c=char(c-'A'+'a');
    return s;
}
struct Reader {
    const Bytes& b;
    Size base;
    void range(Size at,Size n,Size step=1) const {
        need(base<=b.size() && at<=b.size()-base && n<=(b.size()-base-at)/step,
             "Invalid MDL motion range");
    }
    U word(Size at) const {
        range(at,2);
        return U(b[base+at]) | (U(b[base+at+1])<<8);
    }
    U d(Size at) const {return word(at) | (word(at+2)<<16);}
    float f(Size at) const {
        U raw=d(at);
        float x;
        std::memcpy(&x,&raw,4);
        need(std::isfinite(x) && std::abs(x)<1.e6f,"Nonfinite MDL motion");
        return x;
    }
    V vec(Size at) const {return {f(at),f(at+4),f(at+8)};}
    std::string name(Size at) const {
        range(at,1);
        std::string text;
        for(Size i=0;i<32 && base+at+i<b.size() && b[base+at+i];++i) text+=char(b[base+at+i]);
        return lower(std::move(text));
    }
};
V operator+(V a,V b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
V operator*(V a,float s) {return {a.x*s,a.y*s,a.z*s};}
V mix(V a,V b,float t) {return a*(1-t)+b*t;}
struct Quat {float w=1,x=0,y=0,z=0;};
float dot(Quat a,Quat b) {return a.w*b.w+a.x*b.x+a.y*b.y+a.z*b.z;}
Quat operator*(Quat q,float f) {return {q.w*f,q.x*f,q.y*f,q.z*f};}
Quat unit(Quat q) {
    float length=dot(q,q);
    return length>1.e-12f ? q*(1.f/std::sqrt(length)) : Quat{};
}
Quat slerp(Quat a,Quat b,float t) {
    float d=dot(a,b);
    if(d<0) { d=-d; b=b*-1.f; }
    float left=1-t,right=t;
    if(d<.9995f) {
        const float angle=std::acos(d),inv=1.f/std::sin(angle);
        left=std::sin(angle*left)*inv; right=std::sin(angle*right)*inv;
    }
    a=a*left; b=b*right;
    return unit({a.w+b.w,a.x+b.x,a.y+b.y,a.z+b.z});
}
Quat packed(U raw) {
    // Three components occupy 11+11+10 bits. The format fixes the sign
    // of the missing scalar component and quantisation can overshoot one.
    Quat q{0,1.f-float(raw&2047)/1023.f,1.f-float((raw>>11)&2047)/1023.f,
           1.f-float(raw>>22)/511.f};
    q.w=-std::sqrt(std::max(0.f,1.f-dot(q,q)));
    return unit(q);
}
struct Pose {
    V translation{};
    Quat rotation{};
    float scale=1;
};
Bone matrix(const Pose& p) {
    const auto [w,x,y,z]=p.rotation;
    const auto [a,b,c]=p.translation;
    const float s=p.scale;
    return {{{s*(1-2*(y*y+z*z)),2*s*(x*y-z*w),2*s*(x*z+y*w),a},
             {2*s*(x*y+z*w),s*(1-2*(x*x+z*z)),2*s*(y*z-x*w),b},
             {2*s*(x*z-y*w),2*s*(y*z+x*w),s*(1-2*(x*x+y*y)),c}}};
}
Bone compose(const Bone& a,const Bone& b) {
    Bone result;
    for(int i=0;i<3;++i) {
        for(int j=0;j<4;++j) result.m[i][j]=
            a.m[i][0]*b.m[0][j]+a.m[i][1]*b.m[1][j]+a.m[i][2]*b.m[2][j];
        result.m[i][3]+=a.m[i][3];
    }
    return result;
}
Bone inverseBind(const Bone& m) {
    Bone out;
    for(int i=0;i<3;++i) {
        float value=0;
        for(int j=0;j<3;++j) {
            out.m[i][j]=m.m[j][i];
            value-=out.m[i][j]*m.m[j][3];
        }
        out.m[i][3]=value;
    }
    return out;
}

struct Move {float time; V value,incoming{},outgoing{};};
struct Turn {float time; Quat q;};
struct Scale {float time; float value;};
struct MaterialTrack {
    bool curved=false;
    std::vector<Move> colors;
    std::vector<Scale> alpha,amount,speed,width,height;
};
struct Track {
    U parent=0;
    bool curved=false;
    std::vector<Move> moves;
    std::vector<Turn> turns;
    std::vector<Scale> scales;
    std::unique_ptr<MaterialTrack> material;
};
struct Clip {
    float seconds=0,transitionTime=0;
    bool materials=false,emptyHands=false;
    std::vector<Motion::Event> events;
    std::unordered_map<U,Track> tracks;
};
struct Joint {
    U number=0,parentNumber=0;
    Size parent=absent;
    Pose rest;
    Bone inverse;
    bool enabled=false;
};
struct Library {
    std::map<std::string,Clip,std::less<>> clips;
    std::shared_ptr<const Library> parent;
    float scale=1;
    std::vector<Joint> hookPath;
};

template<class F> void tree(Reader r,Size root,F visit) {
    struct Next {Size at,parent,depth;};
    std::vector<Next> stack{{root,absent,0}};
    std::set<Size> seen;
    while(!stack.empty()) {
        auto current=stack.back(); stack.pop_back();
        const Size at=current.at;
        need(at>=196 && current.depth<128 && seen.insert(at).second && seen.size()<=4096,
             "Invalid animated node tree");
        r.range(at,80);
        const Size parent=visit(at,current.parent);
        const Size list=r.d(at+44),count=r.d(at+48);
        need(count<=4096-stack.size(),"Too many animated children");
        if(count) r.range(list,count,4);
        for(Size i=count;i>0;--i) stack.push_back({r.d(list+4*(i-1)),parent,current.depth+1});
    }
}

void controllers(Reader r,Size at,Track& t,Size& keysLeft,bool room,bool activation) {
    const Size keys=r.d(at+56),count=r.d(at+60),values=r.d(at+68),n=r.d(at+72);
    need(count<=1024 && n<=(1<<23),"Oversized PC controller table");
    if(!count) return;
    r.range(keys,count,16);
    if(n) r.range(values,n,4);
    for(Size i=0;i<count;++i) {
        const Size key=keys+i*16;
        const U kind=r.d(key),width=r.word(key+12)&255;
        const Size rows=r.word(key+6),time=r.word(key+8),first=r.word(key+10);
        if(!rows) continue;
        Size stride=0;
        if(kind==8 && (width==3 || width==19)) stride=width==19 ? 9 : 3;
        if(kind==20 && (width==2 || width==4)) stride=width==2 ? 1 : 4;
        if(kind==36 && (width==1 || width==17)) stride=width==17 ? 3 : 1;
        if(room && (kind==76 || kind==100) && (width==3 || width==19)) stride=width==19 ? 9 : 3;
        if(room && (kind==132 || kind==88 || kind==168) && width==1) stride=1;
        if(activation && (kind==172 || kind==176) && width==1) stride=1;
        if(!stride) continue;
        need(rows<=keysLeft && time+rows<=n && first+rows*stride<=n,"Invalid PC animation curve");
        keysLeft-=rows;
        if(kind==8) t.curved=stride==9;
        if(kind>36 && !t.material) t.material=std::make_unique<MaterialTrack>();
        for(Size row=0;row<rows;++row) {
            const float seconds=r.f(values+(time+row)*4);
            const Size value=values+(first+row*stride)*4;
            if(kind==8 || kind==76 || kind==100) {
                Move move{seconds,r.vec(value)};
                if(stride==9) {move.incoming=r.vec(value+12);move.outgoing=r.vec(value+24);}
                if(kind==8) t.moves.push_back(move);
                else {
                    t.material->curved=stride==9;
                    t.material->colors.push_back(move);
                }
            } else if(kind==20) {
                Quat q=stride==1 ? packed(r.d(value)) :
                    unit({r.f(value+12),r.f(value),r.f(value+4),r.f(value+8)});
                t.turns.push_back({seconds,q});
            } else if(kind==36) t.scales.push_back({seconds,std::clamp(r.f(value),0.f,100.f)});
            else if(kind==132) t.material->alpha.push_back({seconds,std::clamp(r.f(value),0.f,1.f)});
            else if(kind==168) t.material->speed.push_back({seconds,r.f(value)});
            else if(kind==172) t.material->width.push_back({seconds,.01f*r.f(value)});
            else if(kind==176) t.material->height.push_back({seconds,.01f*r.f(value)});
            else t.material->amount.push_back({seconds,std::clamp(r.f(value),0.f,512.f)});
        }
    }
    auto earlier=[](const auto& a,const auto& b){return a.time<b.time;};
    std::sort(t.moves.begin(),t.moves.end(),earlier);
    std::sort(t.turns.begin(),t.turns.end(),earlier);
    std::sort(t.scales.begin(),t.scales.end(),earlier);
    if(t.material) {
        auto& m=*t.material;
        std::sort(m.colors.begin(),m.colors.end(),earlier);
        std::sort(m.alpha.begin(),m.alpha.end(),earlier);
        std::sort(m.amount.begin(),m.amount.end(),earlier);
        std::sort(m.speed.begin(),m.speed.end(),earlier);
        std::sort(m.width.begin(),m.width.end(),earlier);
        std::sort(m.height.begin(),m.height.end(),earlier);
    }
}

void clips(Reader r, Library& lib,bool room=false) {
    r.range(0,196);
    const Size table=r.d(88),count=r.d(92);
    need(count<=2048,"Too many animations");
    if(count) r.range(table,count,4);
    Size keysLeft=1600000,nodesLeft=150000;
    for(Size i=0;i<count;++i) {
        const Size h=r.d(table+i*4);
        r.range(h,132);
        const std::string name=r.name(h+8);
        if(name.empty() || !r.d(h+40)) continue;
        Clip clip;
        clip.seconds=std::max(0.f,r.f(h+80));
        clip.transitionTime=std::clamp(r.f(h+84),0.f,.25f);
        const Size events=r.d(h+120),eventCount=r.d(h+124);
        need(eventCount<=1024 && eventCount<=keysLeft,"Too many animation events");
        keysLeft-=eventCount;
        if(eventCount)r.range(events,eventCount,36);
        for(Size event=0;event<eventCount;++event) {
            const Size offset=events+36*event;
            clip.events.push_back({std::clamp(r.f(offset),0.f,clip.seconds),r.name(offset+4)});
        }
        std::stable_sort(clip.events.begin(),clip.events.end(),
            [](const Motion::Event& a,const Motion::Event& b){return a.at<b.at;});
        tree(r,r.d(h+40),[&](Size at,Size parent) {
            need(nodesLeft>0,"Excessive animation tree");
            --nodesLeft;
            const U number=r.word(at+2);
            if(r.d(at+60)) {
                Track track;
                track.parent=parent==absent ? 0 : static_cast<U>(parent);
                controllers(r,at,track,keysLeft,room,room && name=="activate");
                if(track.material) clip.materials=true;
                clip.tracks.emplace(number,std::move(track));
            }
            return number;
        });
        lib.clips.emplace(name,std::move(clip));
    }
}
struct Choice {
    const Clip* clip=nullptr;
    float scale=1,seconds=0;
};
Choice find(const Library* lib,std::string_view name) {
    float scale=1;
    for(;lib;lib=lib->parent.get()) {
        auto it=lib->clips.find(name);
        if(it!=lib->clips.end()) return {&it->second,scale,0};
        scale*=lib->scale;
    }
    return {};
}
Choice resolve(const Library* lib,std::string_view name) {
    auto c=find(lib,name);
    if(c.clip || name.empty()) return c;
    // A non-humanoid can use its own creature set, or a mixture of
    // creature and humanoid actions inherited from different ancestors.
    static constexpr std::pair<std::string_view,std::string_view> variants[]={
        {"walk","cwalk"},{"run","crun"},{"run","cwalk"},{"run","walk"},
        {"walkinj","cwalkinj"},{"runinj","crun"},{"pause1","cpause1"},{"pause2","cpause2"},
        {"pause1","creadyr"},{"pause2","creadyr"},
        {"die","cdie"},{"die","dead"},{"dead","cdead"},{"dead","cdie"},
        {"tlkplead","tlknorm"},{"tlkforce","tlknorm"},{"tlksad","tlknorm"},
        {"tlklaugh","tlknorm"},{"talkinj","tlknorm"},{"listeninj","listen"},
        {"hturnl","chturnl"},{"hturnr","chturnr"},{"pausesh","pause2"},{"pausebrd","pause3"},
        {"pausetrd","pauseinj"},{"pausepsn","pause2"},{"pause3","cpause2"},
        {"dead3","dead"},{"dead3","cdead"},{"disabled","paralyzed"},{"kdtlkangry","kneel"},
        {"fear","horror"},{"horror","fear"},{"prone","ckdbcklp"},{"spasm","disabled"},
        {"kdtlksad","kneel"},{"weld","usecomplp"},{"treatinjlp","treatinj"},
        {"off2on","on"},{"on2off","off"},{"on","animloop01"},{"off","default"},
        {"animloop01","animloop1"},{"animloop02","animloop2"},{"animloop03","animloop3"},
        {"victory","cvictory"},{"taunt","ctaunt"},{"damage","cdamages"},{"spasm","cspasm"},
        {"g1r1","creadyr"},{"g1a1","g0a1"},{"g1a1","b0a1"},{"g1a1","m0a1"},
        {"c2a1","m0a1"},{"c2a1","g0a1"},{"b5a1","b0a1"},{"b6a1","b0a1"},
        {"close","closed"},{"open","opened1"},{"close2open","opening1"},{"open2close","closing1"}
    };
    for(const auto& variant:variants) {
        if(name!=variant.first) continue;
        c=find(lib,variant.second);
        if(c.clip) break;
    }
    return c;
}
Choice select(const Library* lib,std::string_view name,bool weapon,float time,bool loop) {
    Choice chosen=weapon ? find(lib,name.empty() ? "powered" : name) : resolve(lib,name);
    if(!chosen.clip && !weapon) {
        for(const char* fallback:{"pause1","cpause1","default","closed","pause","idle","creadyr"}) {
            chosen=find(lib,fallback);
            if(chosen.clip) break;
        }
    }
    if(chosen.clip && chosen.clip->seconds>1.e-6f)
        chosen.seconds=loop ? std::fmod(time,chosen.clip->seconds) : std::min(time,chosen.clip->seconds);
    return chosen;
}
template<class T,class F> void sampleTrack(const std::vector<T>& keys,float time,F interpolate) {
    if(keys.empty()) return;
    auto it=std::upper_bound(keys.begin(),keys.end(),time,[](float t,const T& key){return t<key.time;});
    if(it==keys.begin()) interpolate(*it,*it,0.f);
    else if(it==keys.end()) interpolate(keys.back(),keys.back(),0.f);
    else {
        const auto& a=*(it-1);
        const float duration=it->time-a.time;
        interpolate(a,*it,duration>0 ? (time-a.time)/duration : 0.f);
    }
}
V interpolate(const Move& a,const Move& b,float t,bool curved) {
    if(!curved) return mix(a.value,b.value,t);
    const V first=a.value+a.outgoing,second=b.value+b.incoming;
    const float s=1.f-t;
    return a.value*(s*s*s)+first*(3*s*s*t)+second*(3*s*t*t)+b.value*(t*t*t);
}
void applyTrack(Pose& result,const Joint& joint,const Choice& chosen,MotionState::Modifier* modifier) {
    if(!chosen.clip || !joint.enabled) return;
    auto found=chosen.clip->tracks.find(joint.number);
    if(found==chosen.clip->tracks.end() || found->second.parent!=joint.parentNumber) return;
    const auto& track=found->second;
    sampleTrack(track.moves,chosen.seconds,[&](const Move& a,const Move& b,float t) {
        const auto offset=interpolate(a,b,t,track.curved);
        result.translation=joint.rest.translation+offset*chosen.scale;
    });
    sampleTrack(track.turns,chosen.seconds,[&](const Turn& a,const Turn& b,float t){
        result.rotation=slerp(a.q,b.q,t);
    });
    sampleTrack(track.scales,chosen.seconds,[&](const Scale& a,const Scale& b,float t){
        result.scale=a.value+(b.value-a.value)*t;
    });
    if(modifier && track.material) {
        const auto& material=*track.material;
        sampleTrack(material.colors,chosen.seconds,[&](const Move& a,const Move& b,float t) {
            modifier->color=interpolate(a,b,t,material.curved);
        });
        sampleTrack(material.alpha,chosen.seconds,[&](const Scale& a,const Scale& b,float t) {
            modifier->opacity=a.value+(b.value-a.value)*t;
        });
        sampleTrack(material.amount,chosen.seconds,[&](const Scale& a,const Scale& b,float t) {
            modifier->amount=a.value+(b.value-a.value)*t;
        });
        sampleTrack(material.speed,chosen.seconds,[&](const Scale& a,const Scale& b,float t) {
            modifier->hasSpeed=true;
            modifier->speed=a.value+(b.value-a.value)*t;
        });
    }
}
Pose evaluate(const Joint& joint,const Choice& chosen,MotionState::Modifier* modifier=nullptr) {
    Pose result=joint.rest;
    applyTrack(result,joint,chosen,modifier);
    return result;
}
// SWMG scripts play a separate clip for every dial, digit and indicator.
// Newer clips override only the controllers they actually key.
struct Layers {
    std::array<Choice,48> tracks;
    Size count=0;
    bool materials=false;
    void selectFrom(const Library* lib,const std::vector<Instance::Layer>& layers) {
        Size start=layers.size()>tracks.size() ? layers.size()-tracks.size() : 0;
        for(Size i=start;i<layers.size();++i) {
            const auto& entry=layers[i];
            auto choice=find(lib,entry.clip);
            if(!choice.clip || entry.time<0) continue;
            const float length=choice.clip->seconds;
            if(length>1.e-6f) choice.seconds=entry.loop ? std::fmod(entry.time,length) : std::min(entry.time,length);
            materials|=choice.clip->materials;
            tracks[count++]=choice;
        }
    }
    void apply(Pose& current,const Joint& joint,MotionState::Modifier* modifier) const {
        for(Size i=0;i<count;++i) applyTrack(current,joint,tracks[i],modifier);
    }
};
struct Part {
    std::shared_ptr<const Library> lib;
    Size first=0,end=0;
    bool weapon=false,headgear=false;
};
// K1 danglymesh constraints are per vertex. Give each panel one extra
// palette row so the normal skinning, culling and shadow paths see the
// same movement. A zero constraint stays on the animated joint.
struct Panel {
    Size node,first,end;
    V point;
    float limit,frequency;

    V sample(MotionState::Spring& state,V anchor,float now) const {
        const auto delta=anchor+state.anchor*-1.f;
        const auto squared=[](V p){return p.x*p.x+p.y*p.y+p.z*p.z;};
        const float dt=now-state.time;
        // Limit the visible displacement without feeding a frame-rate
        // dependent collision impulse into the oscillator.
        const auto bounded=[&] {
            return state.offset*(limit/std::sqrt(limit*limit+squared(state.offset)));
        };
        if(dt==0 && squared(delta)<1.e-10f) return bounded();
        if(state.time<0 || dt<.0001f || dt>.2f || squared(delta)>1.f) {
            // Reset on a camera cut, teleport or return from visibility culling.
            state={anchor,{},{},now};
            return {};
        }
        // Solve a damped oscillator exactly for an anchor moving at constant
        // velocity over this frame. A small drag makes cloth trail a runner.
        const float damping=.72f*frequency;
        const float wave=std::sqrt(frequency*frequency-damping*damping);
        const float decay=std::exp(-damping*dt);
        const float a=decay*std::cos(wave*dt),b=decay*std::sin(wave*dt)/wave;
        const auto speed=delta*(1.f/dt);
        const auto target=speed*(-.10f/frequency);
        const auto x=state.offset+target*-1.f,v=state.velocity+speed*-1.f;
        state.offset=target+x*(a+damping*b)+v*b;
        state.velocity=speed+v*(a-damping*b)+x*(-frequency*frequency*b);
        state.time=now;
        state.anchor=anchor;
        return bounded();
    }
};
struct Program final:Motion {
    std::vector<Joint> joints;
    std::vector<Influence> bindings;
    std::vector<Part> parts;
    std::vector<Panel> panels;
    std::map<std::string,Size,std::less<>> anchors;
    Size head=absent;
    Size rightWeapon=absent;
    int headPriority=0;
    struct RoomNode {
        bool active=false;
        const Clip* loop=nullptr;
    };
    std::vector<RoomNode> roomJoints;
    bool animated(Size i) const noexcept override {
        return roomJoints.empty() || (i<roomJoints.size() && roomJoints[i].active);
    }
    bool anchor_transform(std::string_view tag,const MotionState& state,Bone& result) const override {
        auto it=anchors.find(tag);
        if(it==anchors.end() || it->second>=state.absolute.size()) return false;
        result=state.absolute[it->second];
        return true;
    }
    bool anchor(std::string_view tag,const MotionState& state,Position& result) const override {
        Bone transform;
        if(!anchor_transform(tag,state,transform)) return false;
        result=transform.point({});
        return true;
    }
    Size count() const noexcept override {return joints.size()+panels.size();}
    Size jointCount() const noexcept override {return joints.size();}
    const std::vector<Influence>& influences() const noexcept override {return bindings;}
    Size buffer_bytes() const noexcept override {
        return sizeof(Program)+Motion::buffer_bytes()+joints.capacity()*sizeof(Joint)+
            parts.capacity()*sizeof(Part)+panels.capacity()*sizeof(Panel)+
            roomJoints.capacity()*sizeof(RoomNode);
    }
    float duration(std::string_view clip) const override {
        const auto c=resolve(parts.front().lib.get(),clip);
        return c.clip ? c.clip->seconds : -1.f;
    }
    const std::vector<Event>& events(std::string_view clip) const override {
        const auto c=resolve(parts.front().lib.get(),clip);
        return c.clip ? c.clip->events : Motion::events(clip);
    }
    void sample(const Instance& pose,float clock,MotionState& state,Bone* output) const override {
        const auto& name=pose.clip;
        if(state.clip!=name || state.absolute.empty() || bool(pose.stunt)!=state.external) {
            state.transitioning=!state.absolute.empty() && !state.external && !pose.stunt;
            state.external=bool(pose.stunt);
            state.previous=state.clip;
            state.previousTime=state.last;
            state.previousLoop=state.loop;
            state.started=state.absolute.empty() ? 0.f : clock;
            state.clip=name;
        }
        state.loop=pose.loop;
        state.last=pose.clipTime>=0 ? pose.clipTime : std::max(0.f,clock-state.started);
        const auto age=std::max(0.f,clock-state.started);
        const bool transition=state.transitioning && age<.25f;
        state.absolute.resize(joints.size());
        state.modifiers.clear();
        if(!roomJoints.empty()) state.modifiers.resize(joints.size());
        bool emptyHands=false;
        const bool airborne=!pose.stunt && pose.thrown.progress>=0 && pose.thrown.progress<=1;
        for(const auto& part:parts) {
            const auto lib=pose.stunt && !part.weapon ? pose.stunt.get() : part.lib.get();
            const auto next=part.weapon ? select(lib,pose.weaponClip,true,pose.weaponTime,false) :
                                          select(lib,name,false,state.last,pose.loop);
            if(!part.first && next.clip)emptyHands=next.clip->emptyHands;
            // During a saber throw only the actual airborne weapon leaves
            // its hand. Do not hide the hilt travelling toward the target.
            const bool detached=airborne && part.first==rightWeapon;
            const bool hidden=part.weapon && (part.headgear?pose.hideHeadgear:
                                            pose.hideHands || (emptyHands && !detached));
            Layers layers;
            if(!part.weapon && !pose.stunt && !pose.layers.empty()) layers.selectFrom(lib,pose.layers);
            if(hidden || layers.materials || (next.clip && next.clip->materials)) state.modifiers.resize(joints.size());
            // The speech table is local to the live face, including when
            // another skeleton is driving a cutscene. The original talk
            // clips contain zero-based poses at 30 Hz. Frame zero is
            // silence. Some heads omit the last frame.
            const auto& speech=pose.speech;
            Choice first,second;
            if(speech.weight>0 && !part.weapon) {
                first=second=find(part.lib.get(),"talk");
                if(first.clip) {
                    const auto length=first.clip->seconds;
                    const auto interval=std::abs(length-14.f/30.f)<.001f ? 1.f/30.f : length/15.f;
                    first.seconds=std::min(length,speech.first*interval);
                    second.seconds=std::min(length,speech.second*interval);
                }
            }
            const float fade=next.clip ? next.clip->transitionTime : 0.f;
            Choice previous;
            if(!part.weapon && transition && fade>age)
                previous=select(lib,state.previous,part.weapon,state.previousTime+age,state.previousLoop);
            for(Size i=part.first;i<part.end;++i) {
                const auto& joint=joints[i];
                auto channel=next;
                // Ambient loops run simultaneously on different branches,
                // e.g. warning lamps and traffic outside the same window.
                if(!roomJoints.empty() && roomJoints[i].loop &&
                   (name.compare(0,8,"animloop")==0 || !next.clip || !next.clip->tracks.count(joint.number))) {
                    channel.clip=roomJoints[i].loop;
                    const auto seconds=channel.clip->seconds;
                    channel.seconds=seconds>1.e-6f ? std::fmod(clock,seconds) : 0;
                }
                auto mod=state.modifiers.empty()?nullptr:&state.modifiers[i];
                auto current=evaluate(joint,channel,mod);
                if(previous.clip) {
                    const auto old=evaluate(joint,previous);
                    const float x=age/fade, share=x*x*(3.f-2.f*x);
                    current.translation=mix(old.translation,current.translation,share);
                    current.rotation=slerp(old.rotation,current.rotation,share);
                    current.scale=old.scale+(current.scale-old.scale)*share;
                }
                layers.apply(current,joint,mod);
                if(hidden) mod->opacity=0;
                if(first.clip && joint.enabled) {
                    const auto it=first.clip->tracks.find(joint.number);
                    if(it!=first.clip->tracks.end() && it->second.parent==joint.parentNumber) {
                        const auto a=evaluate(joint,first),b=evaluate(joint,second);
                        if(!it->second.moves.empty()) current.translation=mix(current.translation,
                            mix(a.translation,b.translation,speech.blend),speech.weight);
                        if(!it->second.turns.empty()) current.rotation=slerp(current.rotation,
                            slerp(a.rotation,b.rotation,speech.blend),speech.weight);
                    }
                }
                const Bone local=matrix(current);
                state.absolute[i]=joint.parent==absent ? local : compose(state.absolute[joint.parent],local);
                if(i==rightWeapon && airborne) {
                    // Carry the complete right-hand weapon hierarchy along
                    // the throw. Its original blade animation stays active.
                    const float t=pose.thrown.progress;
                    const float travel=std::sin(3.14159265f*t);
                    const float spin=25.13274123f*t;
                    const auto c=std::cos(spin),s=std::sin(spin);
                    const auto target=pose.thrown.destination;
                    auto& m=state.absolute[i].m;
                    for(int k=0;k<3;++k) {
                        const auto x=m[0][k],y=m[1][k];
                        m[0][k]=c*x-s*y;m[1][k]=s*x+c*y;
                    }
                    m[0][3]+=(target.x-m[0][3])*travel+.48f*std::sin(6.28318531f*t);
                    m[1][3]+=(target.y-m[1][3])*travel;
                    m[2][3]+=(target.z-m[2][3])*travel+.8f*travel*(1.f-travel);
                }
                if(i==head && !pose.stunt && (pose.headYaw!=0 || pose.headPitch!=0) &&
                   std::isfinite(pose.headYaw) && std::isfinite(pose.headPitch)) {
                    // Pitch about local right before turning about up. Only
                    // rotate the basis so the neck pivot stays on the body.
                    const auto c=std::cos(pose.headYaw),s=std::sin(pose.headYaw);
                    const auto cp=std::cos(pose.headPitch),sp=std::sin(pose.headPitch);
                    auto& m=state.absolute[i].m;
                    for(int k=0;k<3;++k) {
                        const auto x=m[0][k],y=cp*m[1][k]-sp*m[2][k];
                        m[2][k]=sp*m[1][k]+cp*m[2][k];
                        m[0][k]=c*x+s*y;
                        m[1][k]=c*y-s*x;
                    }
                }
                output[i]=compose(state.absolute[i],joint.inverse);
            }
        }
        if(panels.empty()) return;
        state.springs.resize(panels.size());
        const auto c=std::cos(pose.yaw),s=std::sin(pose.yaw);
        for(Size i=0;i<panels.size();++i) {
            const auto& panel=panels[i];
            const auto at=state.absolute[panel.node].point(panel.point);
            const auto anchor=pose.origin+V{c*at.x+s*at.y,c*at.y-s*at.x,at.z+pose.lift};
            const auto move=panel.sample(state.springs[i],anchor,clock);
            auto& row=output[joints.size()+i];
            row=output[panel.node];
            row.m[0][3]+=c*move.x-s*move.y;
            row.m[1][3]+=c*move.y+s*move.x;
            row.m[2][3]+=move.z;
        }
    }
};
} // namespace motion

struct AnimationCache {
    explicit AnimationCache(const Resources& db){
        if(!db.has("animations",2017))return;
        const auto animations=db.table("animations");
        for(std::size_t i=0;i<animations.rows();++i)
            if(animations.integer(i,"hideequippeditems",0)>0)
                emptyHands.insert(motion::lower(animations.get(i,"name")));
    }
    std::set<std::string> emptyHands;
    std::map<std::string,std::shared_ptr<const motion::Library>> libraries;
    // Active actors and cached models own their bindings. Indexing a discarded
    // outfit here must not retain a second copy of its skin and joint buffers.
    std::map<std::array<std::string,5>,std::weak_ptr<const motion::Program>> programs;
    std::size_t sourceBytes=0;
};

namespace motion {
// Bake the short birth schedule once per mine prototype. The MDL rate
// curves use the PC animation clock at 30 Hz. Previously emitted smoke
// must keep aging after a curve returns to zero, including after a skip.
void schedule(const Program& program,std::vector<Emitter>& effects) {
    const auto clip=find(program.parts.front().lib.get(),"activate").clip;
    if(!clip) return;
    std::vector<float> events;
    for(const auto& e:clip->events) if(e.name=="detonate") events.push_back(e.at);
    const Size explosions=std::count_if(effects.begin(),effects.end(),[](const auto& e){return e.explosion;});
    Size burst=0,remaining=4096;
    for(auto& e:effects) {
        auto births=std::make_shared<std::vector<Emitter::Birth>>();
        e.activation=births;
        if(!remaining || e.joint.node>=program.jointCount()) continue;
        if(e.explosion) {
            // The event list repeats a timestamp for simultaneous bursts.
            // Keep the model's emitter order within each group.
            for(Size i=burst++;i<events.size() && remaining;i+=explosions) {
                const auto count=std::min(remaining,Size(std::clamp(e.rate,1.f,128.f)));
                births->insert(births->end(),count,{events[i],e.width,e.height});
                remaining-=count;
            }
            e.life=std::max(e.life,1.f/24);
            continue;
        }
        const auto it=clip->tracks.find(program.joints[e.joint.node].number);
        if(it==clip->tracks.end() || !it->second.material) continue;
        const auto& track=*it->second.material;
        const auto value=[](const std::vector<Scale>& keys,float time,float rest) {
            sampleTrack(keys,time,[&](const Scale& a,const Scale& b,float t) {rest=a.value+(b.value-a.value)*t;});
            return rest;
        };
        float carry=0,rate=value(track.amount,0,e.rate);
        const auto end=static_cast<unsigned>(std::ceil(std::min(15.f,clip->seconds)*30.f));
        for(unsigned frame=1;frame<=end && remaining;++frame) {
            const float now=frame/30.f;
            const float next=value(track.amount,now,e.rate);
            const float count=(rate+next)/60.f;
            carry+=count;
            while(carry>=1 && remaining) {
                carry-=1;
                const float t=now-carry/(30*count);
                births->push_back({t,value(track.width,t,e.width),value(track.height,t,e.height)});
                --remaining;
            }
            rate=next;
        }
    }
}

std::shared_ptr<const Library> source(AnimationCache& cache,const Resources& db,
                                      const std::string& name,Reader mdl,Size depth=0) {
    if(auto hit=cache.libraries.find(name);hit!=cache.libraries.end()) return hit->second;
    need(depth<12 && cache.libraries.size()<2048,"Invalid PC supermodel hierarchy");
    cache.sourceBytes+=mdl.b.size();
    need(cache.sourceBytes<=256*1024*1024,"Excessive motion data");
    auto lib=std::make_shared<Library>();
    clips(mdl,*lib,true);
    for(auto& [key,clip]:lib->clips)clip.emptyHands=cache.emptyHands.count(key)!=0;
    const auto parent=mdl.name(136);
    // A few stock heads reference supermodels that were never shipped.
    // Their own motion and attachment to the body's headhook remain usable.
    if(parent!="null" && !parent.empty() && parent!=name && db.has(parent,2002)) {
        lib->scale=mdl.f(132);
        if(lib->scale<=0 || lib->scale>10) lib->scale=1;
        if(auto chain=cache.libraries.find(parent);chain!=cache.libraries.end()) lib->parent=chain->second;
        else {
            const auto other=db.read(parent,2002);
            lib->parent=source(cache,db,parent,Reader{other,12},depth+1);
        }
    }
    cache.libraries.emplace(name,lib);
    return lib;
}

void weights(Program& program,Reader mdl,Reader mdx,Size node,Size index,Size first) {
    const Size h=node+80;
    mdl.range(h,332);
    const Size count=(mdl.word(node)&0x800) && mdl.word(h+304) ? 16 : mdl.word(h+304);
    if(!count || !mdl.d(h+12) || !mdl.b[mdl.base+h+313]) return;
    need(program.bindings.size()+count<=1000000,"Too many skin vertices");
    Influence rigid;
    rigid.nodes[0]=static_cast<std::uint16_t>(index);
    if(!(mdl.word(node)&64u)) {
        const auto start=program.bindings.size();
        program.bindings.insert(program.bindings.end(),count,rigid);
        if((mdl.word(node)&0x100u) && mdl.b[mdl.base+80]==4 && program.panels.size()<64) {
            mdl.range(h+332,24);
            const Size offset=mdl.d(h+332),stride=mdl.d(h+252),base=mdl.d(h+324),pos=mdl.d(h+260);
            if(mdl.d(h+336)!=count || stride>4096 || pos+12>stride) return;
            mdl.range(offset,count,4);
            mdx.range(base,count,stride);
            const auto travel=std::clamp(mdl.f(h+344),0.f,.18f);
            if(travel<.0001f) return;
            const auto stiffness=std::clamp(mdl.f(h+348),.1f,10.f);
            const auto period=std::clamp(mdl.f(h+352),1.f,20.f);
            const auto frequency=std::clamp(62.83185f*std::sqrt(stiffness)/period,14.f,42.f);
            V center{};
            float total=0,pinned=0;
            for(Size i=0;i<count;++i) {
                const float weight=std::clamp(mdl.f(offset+i*4)/255.f,0.f,1.f);
                if(weight<.0001f) {pinned=1;continue;}
                pinned=std::max(pinned,1.f-weight);
                center=center+mdx.vec(base+i*stride+pos)*weight;
                total+=weight;
                program.bindings[start+i].weights={1.f-weight,weight,0,0};
            }
            // Uniformly loose fringe meshes have no fixed edge. Give
            // them a smaller range to keep the roots against the scalp.
            const float limit=travel*std::max(pinned,.15f);
            if(total>0) program.panels.push_back({index,start,start+count,center*(1.f/total),limit,frequency});
        }
        return;
    }
    mdl.range(h+332,108);
    const Size stride=mdl.d(h+252),base=mdl.d(h+324);
    const Size offW=mdl.d(h+344),offI=mdl.d(h+348),map=mdl.d(h+352),bones=mdl.d(h+356);
    need(stride<=4096 && offW+16<=stride && offI+16<=stride && bones<=4096,"Invalid skin stride");
    mdx.range(base,count,stride);
    mdl.range(map,bones,4);
    std::array<Size,64> bySlot;
    bySlot.fill(absent);
    for(Size n=0;n<bones;++n) {
        const float slot=mdl.f(map+4*n);
        if(slot<0) continue;
        need(slot<float(bySlot.size()) && std::floor(slot)==slot && first+n<65536,"Invalid skin palette");
        bySlot[Size(slot)]=first+n;
    }
    for(Size i=0;i<count;++i) {
        const Size at=base+i*stride;
        Influence influence;
        float total=0;
        for(Size j=0;j<4;++j) {
            const float w=mdx.f(at+offW+4*j);
            influence.weights[j]=0;
            if(w<=0) continue;
            const float bone=mdx.f(at+offI+4*j);
            need(bone>=0 && bone<float(bySlot.size()) && std::floor(bone)==bone &&
                 bySlot[Size(bone)]!=absent,"Invalid skin weight");
            influence.nodes[j]=static_cast<std::uint16_t>(bySlot[Size(bone)]);
            influence.weights[j]=w;
            total+=w;
        }
        if(total<1.e-6f) influence=rigid;
        else for(float& w:influence.weights) w/=total;
        program.bindings.push_back(influence);
    }
}

struct Hooks {Size head=absent,right=absent,left=absent,mask=absent;};
Pose bindPose(Reader mdl,Size node) {
    return {mdl.vec(node+16),unit({mdl.f(node+28),mdl.f(node+32),mdl.f(node+36),mdl.f(node+40)})};
}

Stunt load_hook(const Resources& db,const std::string& model,std::string_view hookName,Size& budget) {
    if(model.empty() || !db.has(model,2002)) return {};
    auto bytes=db.read(model,2002);
    need(bytes.size()<=budget,"Excessive cutscene motion data");
    budget-=bytes.size();
    const Reader mdl{bytes,12};
    auto lib=std::make_shared<Library>();
    clips(mdl,*lib);
    if(hookName.empty()) return lib;
    const Size labels=mdl.d(184),count=mdl.d(188);
    if(!count) return {};
    mdl.range(labels,count,4);
    std::vector<Joint> nodes;
    Size hook=absent;
    tree(mdl,mdl.d(40),[&](Size node,Size parent) {
        Joint j;
        j.number=mdl.word(node+2);
        j.parent=parent;
        j.parentNumber=parent==absent ? 0 : nodes[parent].number;
        j.enabled=true;
        j.rest=bindPose(mdl,node);
        const auto label=mdl.word(node+4);
        if(label<count && mdl.name(mdl.d(labels+4*label))==hookName) hook=nodes.size();
        nodes.push_back(j);
        return nodes.size()-1;
    });
    if(hook==absent) return {};
    // Geometry and effect nodes may share the model. Evaluate only the
    // parent chain leading to the requested camera or model attachment.
    for(;hook!=absent;hook=nodes[hook].parent) lib->hookPath.push_back(nodes[hook]);
    std::reverse(lib->hookPath.begin(),lib->hookPath.end());
    return lib;
}
float duration(const Stunt& model,std::string_view clip) {
    auto c=find(model.get(),clip);
    return c.clip ? c.clip->seconds : -1.f;
}
bool sample_hook(const Stunt& model,std::string_view clip,float seconds,bool loop,Bone& result) {
    if(!model || model->hookPath.empty() || (!clip.empty() && duration(model,clip)<0)) return false;
    const auto chosen=clip.empty() ? Choice{} : select(model.get(),clip,false,std::max(0.f,seconds),loop);
    result=Bone{};
    for(const auto& j:model->hookPath) result=compose(result,matrix(evaluate(j,chosen)));
    return true;
}
bool sample_hook(const Stunt& model,const std::vector<Instance::Layer>& layers,Bone& result) {
    if(!model || model->hookPath.empty()) return false;
    Layers active;
    active.selectFrom(model.get(),layers);
    result=Bone{};
    for(const auto& joint:model->hookPath) {
        auto local=joint.rest;
        active.apply(local,joint,nullptr);
        result=compose(result,matrix(local));
    }
    return true;
}
Bone placed_camera(const std::array<float,4>& orientation,float pitch) {
    const auto [x,y,z,w]=orientation;
    const Pose aroundZ{{},unit({w,x,y,z})},aroundX{{},{std::cos(pitch*.5f),std::sin(pitch*.5f),0,0}};
    return compose(matrix(aroundZ),matrix(aroundX));
}
void part(AnimationCache& cache,Program& p,const Resources& db,const std::string& name,
          std::vector<Bone>& bind,Size attachment,Hooks* hooks,bool weapon=false,bool left=false,bool headgear=false) {
    const auto mdlBytes=db.read(name,2002), mdxBytes=db.read(name,3008);
    Reader mdl{mdlBytes,12},mdx{mdxBytes,0};
    mdl.range(0,196);
    const auto lib=source(cache,db,name,mdl);
    const Size root=mdl.d(40),animRoot=mdl.d(168),labels=mdl.d(184),names=mdl.d(188);
    if(names) mdl.range(labels,names,4);
    const Size first=p.joints.size();
    const Size firstVertex=p.bindings.size();
    tree(mdl,root,[&](Size node,Size localParent) {
        const Size index=p.joints.size();
        need(index<65536,"Too many animation bones");
        Joint j;
        j.number=mdl.word(node+2);
        j.parent=localParent==absent ? attachment : localParent;
        j.parentNumber=localParent==absent ? 0 : p.joints[j.parent].number;
        j.enabled=node==animRoot || (localParent!=absent && p.joints[localParent].enabled);
        j.rest=bindPose(mdl,node);
        auto transform=matrix(j.rest);
        if(j.parent!=absent) transform=compose(bind[j.parent],transform);
        bind.push_back(transform);
        // The vertex stream was placed in model space at load time. Its
        // inverse bind is therefore the inverse of each absolute joint.
        j.inverse=inverseBind(transform);
        p.joints.push_back(j);
        const Size label=mdl.word(node+4);
        if(label<names) {
            const auto tag=mdl.name(mdl.d(labels+label*4));
            if(!weapon) {
                if(tag=="head_g" || tag=="f_jaw_g" || tag=="f_lmc_g" || tag=="f_rmc_g" ||
                   tag=="f_mdbrw_g" || tag=="f_lbrw_g" || tag=="f_rbrw_g" ||
                   tag=="eyela" || tag=="eyera" || tag=="eyellid" || tag=="eyerlid")
                    p.anchors[tag]=index;
                int priority=tag=="hturn_g" ? 4 : tag=="head_g" ? 3 :
                    tag=="head" && !(mdl.word(node)&64u) ? 2 : tag=="headhook" ? 1 : 0;
                if(priority>p.headPriority) {
                    p.head=index;
                    p.headPriority=priority;
                    p.anchors["headturn"]=index;
                }
            }
            if(hooks) {
                if(tag=="headhook") hooks->head=index;
                else if(tag=="rhand") hooks->right=index;
                else if(tag=="lhand") hooks->left=index;
                else if(tag=="gogglehook" || (tag=="maskhook" && hooks->mask==absent)) hooks->mask=index;
                if(tag=="rhand" || tag=="lhand" || tag=="impact" || tag=="headhook" || tag=="bullethook")
                    p.anchors[tag]=index;
            } else if(weapon && (tag=="bullethook" || tag=="muzzlehook")) p.anchors[left ? "left"+tag : tag]=index;
        }
        const auto flags=mdl.word(node);
        if((flags&32) && !(flags&0x0280)) weights(p,mdl,mdx,node,index,first);
        return index;
    });
    for(Size i=firstVertex;i<p.bindings.size();++i)
        for(auto node:p.bindings[i].nodes) need(node<p.joints.size(),"Missing palette joint");
    p.parts.push_back({lib,first,p.joints.size(),weapon,headgear});
}
} // namespace motion

std::shared_ptr<const Motion> load_room_motion(const std::vector<std::uint8_t>& bytes) {
    using namespace motion;
    Reader mdl{bytes,12};
    if(!mdl.d(92)) return {};
    auto lib=std::make_shared<Library>();
    clips(mdl,*lib,true);
    if(lib->clips.empty()) return {};
    auto p=std::make_shared<Program>();
    std::vector<Bone> bind;
    tree(mdl,mdl.d(40),[&](Size node,Size parent) {
        Joint j;
        j.number=mdl.word(node+2);
        j.parent=parent;
        j.parentNumber=parent==absent ? 0 : p->joints[parent].number;
        j.enabled=true;
        j.rest=bindPose(mdl,node);
        auto transform=matrix(j.rest);
        if(parent!=absent) transform=compose(bind[parent],transform);
        bind.push_back(transform);
        j.inverse=inverseBind(transform);
        p->joints.push_back(j);
        Program::RoomNode info;
        info.active=parent!=absent && p->roomJoints[parent].active;
        for(const auto& kv:lib->clips) if(kv.second.tracks.count(j.number)) {
            info.active=true;
            if(kv.first.compare(0,8,"animloop")==0) info.loop=&kv.second;
        }
        p->roomJoints.push_back(info);
        return p->joints.size()-1;
    });
    p->parts.push_back({lib,0,p->joints.size(),false});
    return p;
}

namespace {
// The English PC nwscript.nss names three groups, with 116 serving
// both forms of the choke gesture. Resolve against each actual model.
std::string_view script_name(int id) {
    static constexpr std::string_view looping[]={
        "pause1","pause2","listen","meditate","meditate","tlknorm","tlkplead","tlkforce","tlklaugh",
        "tlksad","getfromgnd","getfromtbl","pausetrd","pausepsn","flirt","usecomplp","dance","dance1",
        "horror","g1r1","disabled","spasm","sleep","prone","pause3","weld","dead","talkinj","listeninj",
        "treatinjlp","dead3","kdtlkangry","kdtlksad"
    };
    static constexpr std::string_view gesture[]={
        "hturnl","hturnr","pausesh","pausebrd","salute","bow","greeting","taunt","victory","victory",
        "victory","","inject","usecomp","persuade","activate","choke","throwgren","throwgren1",
        "usecomp","treatinj"
    };
    static constexpr std::string_view placeable[]={
        "off2on","on2off","close2open","open2close","animloop01","animloop02","animloop03","animloop04",
        "animloop05","animloop06","animloop07","animloop08","animloop09","animloop10"
    };
    if(id>=0 && id<=32) return looping[id];
    if(id>=100 && id<=120) return gesture[id-100];
    if(id>=200 && id<=213) return placeable[id-200];
    if(id==interaction_motion::door)return "unlockdr";
    if(id==interaction_motion::container)return "unlockcntr";
    if(id==interaction_motion::mine)return "disablemine";
    return {};
}
bool script_loop(int id) {return (id>=0 && id<=32) || id==116 || (id>=204 && id<=213);}
float script_rate(float speed) {return std::isfinite(speed) && speed>0 ? std::clamp(speed,.01f,100.f) : 1.f;}
} // namespace

float script_duration(const Motion* model,int id,float speed,float requested) {
    const auto clip=script_name(id);
    if(clip.empty()) return 0;
    if(script_loop(id) && std::isfinite(requested)) {
        if(requested<0) return -1;
        if(requested>0) return requested;
    }
    const float duration=model?model->duration(clip):-1;
    return (duration>0?duration:1.f)/script_rate(speed);
}
bool script_animation(const Motion* model,int id,float speed,float elapsed,Instance& out) {
    const auto clip=script_name(id);
    if(clip.empty()) return false;
    if(model && model->duration(clip)<0) return false;
    out.clip=clip;
    out.clipTime=std::max(0.f,elapsed)*script_rate(speed);
    out.loop=script_loop(id);
    return true;
}
std::string placeable_clip(int animationState,bool open) {
    if(animationState==3) return "dead";
    if(animationState==4) return "on";
    if(animationState==5) return "off";
    return open?"open":"close";
}

std::shared_ptr<const Motion> load_motion(std::shared_ptr<AnimationCache>& cache,
    const Resources& db,const ModelSpec& spec,std::vector<Emitter>* activation) {
    using namespace motion;
    if(!cache) cache=std::make_shared<AnimationCache>(db);
    const std::array<std::string,5> key={lower(spec.body),lower(spec.head),lower(spec.rightHand),
                                         lower(spec.leftHand),lower(spec.mask)};
    if(auto hit=cache->programs.find(key);hit!=cache->programs.end()) {
        if(auto live=hit->second.lock()) {
            if(activation) schedule(*live,*activation);
            return live;
        }
        cache->programs.erase(hit);
    }
    auto program=std::make_shared<Program>();
    std::vector<Bone> bind;
    Hooks hooks,face;
    part(*cache,*program,db,key[0],bind,absent,&hooks);
    if(!key[1].empty()) part(*cache,*program,db,key[1],bind,hooks.head,&face);
    if(!key[2].empty() && hooks.right!=absent) {
        program->rightWeapon=program->joints.size();
        program->anchors["rightweapon"]=program->rightWeapon;
        part(*cache,*program,db,key[2],bind,hooks.right,nullptr,true);
    }
    if(!key[3].empty() && hooks.left!=absent) part(*cache,*program,db,key[3],bind,hooks.left,nullptr,true,true);
    if(!key[4].empty() && face.mask!=absent) part(*cache,*program,db,key[4],bind,face.mask,nullptr,true,false,true);
    need(program->count()<=65536,"Too many animation palette entries");
    for(Size i=0;i<program->panels.size();++i) {
        const auto& panel=program->panels[i];
        for(Size j=panel.first;j<panel.end;++j) {
            auto& link=program->bindings[j];
            if(link.weights[1]>0) link.nodes[1]=static_cast<std::uint16_t>(program->jointCount()+i);
        }
    }
    bool hasMotion=false;
    for(const auto& p:program->parts) if(p.lib->parent || !p.lib->clips.empty()) hasMotion=true;
    if(!hasMotion) program.reset();
    if(activation && program) schedule(*program,*activation);
    if(program) {
        constexpr Size limit=2048;
        if(cache->programs.size()>=limit)
            std::erase_if(cache->programs,[](const auto& entry){return entry.second.expired();});
        if(cache->programs.size()<limit) cache->programs.emplace(key,program);
    }
    return program;
}
} // namespace k1
