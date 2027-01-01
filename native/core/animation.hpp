// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "geometry.hpp"
#include <array>
#include <string_view>

namespace k1 {
struct Influence {
    std::array<std::uint16_t,4> nodes{};
    std::array<float,4> weights{1,0,0,0};
};

struct Bone {
    float m[3][4]={{1,0,0,0},{0,1,0,0},{0,0,1,0}};
    Position point(Position v) const {
        return {m[0][0]*v.x+m[0][1]*v.y+m[0][2]*v.z+m[0][3],
                m[1][0]*v.x+m[1][1]*v.y+m[1][2]*v.z+m[1][3],
                m[2][0]*v.x+m[2][1]*v.y+m[2][2]*v.z+m[2][3]};
    }
};

struct MotionState {
    std::string clip,previous;
    float started=0,last=0,previousTime=0;
    bool loop=true,previousLoop=true;
    bool external=false,transitioning=false;
    std::vector<Bone> absolute;
    struct Modifier {
        Position color{-1,-1,-1}; // Self-illumination or light color.
        float opacity=-1,amount=-1; // Light radius or emitter rate.
        float speed=0;
        bool hasSpeed=false;
    };
    std::vector<Modifier> modifiers;
    struct Spring {
        Position anchor{},offset{},velocity{};
        float time=-1;
    };
    std::vector<Spring> springs;
};

// Immutable parsed motions and bind weights can be shared between every
// occurrence of the same model. Each actor owns a separate MotionState cursor.
class Motion {
public:
    struct Event {float at=0;std::string name;};
    virtual ~Motion()=default;
    virtual std::size_t count() const noexcept=0;
    virtual std::size_t jointCount() const noexcept {return count();}
    virtual const std::vector<Influence>& influences() const noexcept=0;
    // Per-model buffers only. Animation libraries are shared across outfits.
    virtual std::size_t buffer_bytes() const noexcept {
        return influences().capacity()*sizeof(Influence);
    }
    virtual float duration(std::string_view clip) const=0;
    virtual const std::vector<Event>& events(std::string_view) const {
        static const std::vector<Event> none;
        return none;
    }
    virtual bool animated(std::size_t) const noexcept { return true; }
    virtual bool anchor(std::string_view,const MotionState&,Position&) const {return false;}
    virtual bool anchor_transform(std::string_view,const MotionState&,Bone&) const {return false;}
    virtual void sample(const Instance& pose,float clock,MotionState& state,Bone* output) const=0;
};
std::shared_ptr<const Motion> load_motion(std::shared_ptr<AnimationCache>& cache,
    const Resources& db,const ModelSpec& spec,std::vector<Emitter>* activation=nullptr);
std::shared_ptr<const Motion> load_room_motion(const std::vector<std::uint8_t>& mdl);
// Presentation-only poses use negative IDs below death (-2) and attack (-3).
// They never enqueue or delay an action.
namespace interaction_motion {
constexpr int door=-4,container=-5,mine=-6;
constexpr bool tool(int id){return id==door||id==container||id==mine;}
}
// Trap activation messages use these animations.2da rows directly. A
// spent trigger stays visible only until the non-looping model clip ends.
namespace trap_motion {
constexpr int activate=348,deactivate=349,detect=350;
constexpr bool spent(int id){return id==activate||id==deactivate;}
constexpr auto clip(int id){
    return id==activate?"activate":id==deactivate?"deactivate":id==detect?"detect":"default";
}
}
// NWScript animation constants are a separate namespace from DLG and
// animations.2da rows. A negative duration indicates an indefinite loop.
float script_duration(const Motion* motion,int id,float speed,float requested);
bool script_animation(const Motion* motion,int id,float speed,float elapsed,Instance& out);
std::string placeable_clip(int animationState,bool open);

struct RoomCursor {
    MotionState state;
    std::uint32_t revision=0;
    float started=0;
    void sample(const RoomMotion& room,float elapsed,Bone* output) {
        if(revision!=room.revision) {
            revision=room.revision;
            started=elapsed;
            state={};
        }
        Instance pose=room.pose;
        pose.clipTime=(elapsed-started)*room.speed;
        room.motion->sample(pose,elapsed,state,output);
        // Layout translation was included in the vertex stream. Move the
        // rotation pivot from the origin of the area to that of the room.
        const auto p=room.origin;
        const float v[]={p.x,p.y,p.z};
        for(std::size_t i=0;i<room.motion->count();++i) {
            if(!room.motion->animated(i)) continue;
            for(int j=0;j<3;++j) {
                auto& m=output[i].m[j];
                m[3]+=v[j]-(m[0]*p.x+m[1]*p.y+m[2]*p.z);
            }
        }
    }
};

// Cutscene MDLs contain animation and dummy nodes and need no MDX file.
namespace motion {
using Stunt=std::shared_ptr<const Library>;
Stunt load_hook(const Resources& db,const std::string& model,std::string_view hookName,std::size_t& budget);
float duration(const Stunt& model,std::string_view clip);
bool sample_hook(const Stunt& model,std::string_view clip,float seconds,bool loop,Bone& result);
bool sample_hook(const Stunt& model,const std::vector<Instance::Layer>& layers,Bone& result);
Bone placed_camera(const std::array<float,4>& orientation,float pitch);
}
} // namespace k1
