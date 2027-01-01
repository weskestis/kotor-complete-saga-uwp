// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "texture.hpp"
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace k1 {
class Resources;
class Motion;
struct RoomCamera;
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
    float headPitch=0; // Radians above horizontal, around the neck pivot.
    struct Layer {
        std::string clip;
        float time=0;
        bool loop=false;
    };
    std::vector<Layer> layers{}; // Concurrent minigame tracks, oldest first.
    struct Field {
        std::string texture{};
        Position color{};
        float opacity=1,time=0;
    };
    Field field{}; // Shield, cloaking or Force effect on the animated skin.
    struct Flight {
        Position destination{}; // In actor space
        float progress=-1; // 0 to 1 from release to catch
    };
    Flight thrown{};
    bool hideHands=false,hideHeadgear=false; // Temporary DLG attachment visibility.
};
struct ModelSpec {
    std::string body, skin, head, face;
    std::string rightHand{}, leftHand{};
    std::string mask{};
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
    std::uint32_t areaRoom=0;
    // A solid body mesh may share an RGBA texture with translucent trim.
    bool solidSkin=false;
    Blend materialBlend(const Texture& image) const {
        return solidSkin && image.blend==Blend::Alpha && image.waterAlpha<0 && !image.decal
            ? Blend::Opaque : image.blend;
    }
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
    std::uint32_t areaRoom=0;
    // An activated trap advances on its own non-looping animation clock.
    struct Birth {float time,width,height;};
    std::shared_ptr<const std::vector<Birth>> activation{};
    bool explosion=false;
};

// PC VIS rows describe sets of potentially visible LYT rooms. The camera
// can cross a doorway independently of the player. Combine nearby rows,
// keeping room zero (actors and unknown geometry) and unlisted scenery.
struct Visibility {
    using Mask=std::bitset<513>;
    struct Room {
        Position lo,hi;
        std::uint32_t index=0;
        Mask visible{};
        bool contains(Position p,float margin) const {
            return p.x>=lo.x-margin && p.x<=hi.x+margin && p.y>=lo.y-margin && p.y<=hi.y+margin &&
                   p.z>=lo.z-margin && p.z<=hi.z+margin;
        }
    };
    std::vector<Room> rooms;
    Mask camera(Position eye,Position forward) const {
        Mask result;
        const auto ahead=Position{eye.x+3*forward.x,eye.y+3*forward.y,eye.z+3*forward.z};
        for(const auto& room:rooms) {
            if(room.contains(eye,1.f) || room.contains(ahead,1.f)) result|=room.visible;
        }
        if(result.none()) result.set();
        return result;
    }
    bool actor(const Mask& mask,Position feet,float margin=1.f) const {
        bool placed=false;
        for(const auto& room:rooms) if(room.contains(feet,margin)) {
            placed=true;
            if(mask[room.index]) return true;
        }
        return !placed;
    }
};

struct Grass {
    struct Site { Position base; unsigned quadrant=0; };
    struct Patch { float x=0,y=0; std::vector<Site> sites{}; };
    std::vector<Patch> patches;
    std::string texture;
    float size=1,wind=0;
    void scatter(const Resources&,const std::vector<std::string>& rooms,
                 float density,std::array<float,4> probabilities);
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
    std::shared_ptr<const Visibility> visibility{};
    std::shared_ptr<const Grass> grass{};
};

Geometry load_geometry(const Resources& db, std::string layout = "m01aa");
Geometry load_title_scene(const Resources& db);
RoomCamera title_camera(const Geometry& scene,float aspect);
Geometry load_chargen_scene(const Resources& db,int appearance);
RoomCamera chargen_camera(const Geometry& scene,float aspect,float center=.83f);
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
