// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "texture.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace k1 {
class Resources;
class Motion;
struct Module;
struct AnimationCache;
struct SceneCache;
namespace motion { struct Library; }
struct Position { float x = 0, y = 0, z = 0; };
struct Surface {
    Position normal{};
    float u=0, v=0, lightU=0, lightV=0;
};
struct SpeechPose {
    std::uint8_t first=0,second=0;
    float blend=0,weight=0;
};
struct CombatSprite {
    std::string texture;
    Position start{},end{},color{1,1,1};
    float size=.1f,alpha=1;
    unsigned columns=1,rows=1,frame=0;
    bool additive=true;
};
struct Instance {
    Position origin{};
    float yaw=0; // Radians from +Y toward +X. Actors face +Y at rest.
    bool visible=true;
    float lift=0; // Local Z offset for vertically sliding doors.
    std::string clip{}; // Empty selects the model's idle animation.
    float clipTime=-1; // Seconds. A negative value follows the render clock.
    bool loop=true;
    std::shared_ptr<const motion::Library> stunt{}; // Optional external DLG motion source.
    SpeechPose speech{};
    float pitch=0,roll=0; // Local roll, then pitch (+Y toward +Z), then yaw.
    std::string weaponClip{};
    float weaponTime=0;
    std::vector<CombatSprite> bursts{};
    float headYaw=0; // Positive turns to the actor's right.
    struct Layer {
        std::string clip;
        float time=0;
        bool loop=false;
    };
    std::vector<Layer> layers{}; // Concurrent minigame tracks, oldest first.
};
struct ModelSpec {
    std::string body, skin, head, face;
    std::string rightHand{}, leftHand{};
};
struct RoomMotion {
    std::string name;
    Position origin{};
    std::shared_ptr<const Motion> motion;
    Instance pose{};
    float speed=1;
    std::uint32_t revision=0;
};
struct RoomJoint {
    std::uint32_t room=0,node=0; // Room is one-based, zero for static geometry.
};
struct VideoEffect {
    Position tint{1,1,1};
    float saturation=1;
    bool scanNoise=false;
};
struct AreaEnvironment {
    Position fog{},ambient{};
    float fogNear=0,fogFar=0;
    float distance=3.2f,pitch=-.122173f,height=.45f,fov=55.f;
    std::vector<VideoEffect> video;
    float shadowOpacity=0;
};
struct Section {
    std::uint32_t start=0, count=0;
    std::string base, lightmap;
    Position tint{1,1,1};
    int object=-1;
    float opacity=1;
    RoomJoint joint{};
    bool fog=true,background=false;
    float scrollU=0,scrollV=0,jitter=0,jitterSpeed=0;
    Position emission{};
    bool cockpit=false;
};
struct PointLight {
    Position origin{},color{1,1,1};
    float radius=0,brightness=1;
    RoomJoint joint{};
    bool shadow=false;
};
struct Emitter {
    struct Appearance {
        Position color{1,1,1};
        float alpha=1,size=1;
    };
    Position origin{},x{1,0,0},y{0,1,0},z{0,0,1};
    std::string texture;
    int object=-1;
    bool additive=false,single=false,upright=false;
    float width=0,height=0,rate=0,life=0,velocity=0,randomVelocity=0,spread=0;
    float gravity=0,spin=0,blur=0,middle=.5f;
    unsigned columns=1,rows=1,first=0,last=0;
    float fps=0;
    Appearance start{},mid{},end{};
    RoomJoint joint{};
};

// Room positions are already in world coordinates. Actor sections use
// local coordinates with a separately updateable instance transform.
struct Geometry {
    std::vector<Position> vertices;
    std::vector<std::uint32_t> indices;
    std::size_t rooms = 0;
    std::vector<Surface> surfaces;
    std::vector<Section> sections;
    std::vector<PointLight> lights;
    std::vector<Emitter> emitters;
    std::map<std::string,Texture> textures;
    std::vector<Instance> instances;
    struct Rig {
        std::uint32_t first;
        std::shared_ptr<const Motion> motion;
        std::string body{};
        float height=1.8f;
        bool castsShadow=false;
    };
    std::vector<Rig> rigs;
    std::shared_ptr<AnimationCache> animations{};
    std::vector<std::shared_ptr<RoomMotion>> roomMotions;
    AreaEnvironment environment{};
    std::shared_ptr<SceneCache> cache{};
};

Geometry load_geometry(const Resources& db, std::string layout = "m01aa");
bool play_room(Geometry& scene,const std::string& room,int animation,float speed=1.f,bool loop=true);
void apply_environment(Geometry& scene,const Resources& db,const Module& module);
float model_height(const Geometry& scene,const std::vector<std::uint32_t>& actors,std::uint32_t actor);
// Model-local triangles of a hidden collision proxy, before placement.
std::vector<Position> collision_mesh(const Resources& db,const std::string& model,
                                     const std::string& label="hitbump");
std::vector<Emitter> load_emitters(const Resources& db,const std::string& model);
void append_model(Geometry& scene,const Resources& db,const ModelSpec& model,Instance instance);
void append_models(Geometry& scene,const Resources& db,
                   const std::vector<std::pair<ModelSpec, Instance>>& models);
// Keeps the loaded layout, model cache, environment and room cursors intact.
void replace_models(Geometry& scene,const Resources& db,
                    const std::vector<std::pair<ModelSpec, Instance>>& models);
} // namespace k1
