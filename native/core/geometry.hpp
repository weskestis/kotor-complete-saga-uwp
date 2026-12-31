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
struct AnimationCache;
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
};
struct ModelSpec {
    std::string body, skin, head, face;
    std::string rightHand{}, leftHand{};
};
struct Section {
    std::uint32_t start=0, count=0;
    std::string base, lightmap;
    Position tint{1,1,1};
    int object=-1;
};

// Room positions are already in world coordinates. Actor sections use
// local coordinates with a separately updateable instance transform.
struct Geometry {
    std::vector<Position> vertices;
    std::vector<std::uint32_t> indices;
    std::size_t rooms = 0;
    std::vector<Surface> surfaces;
    std::vector<Section> sections;
    std::map<std::string,Texture> textures;
    std::vector<Instance> instances;
    struct Rig {
        std::uint32_t first;
        std::shared_ptr<const Motion> motion;
        std::string body{};
    };
    std::vector<Rig> rigs;
    std::shared_ptr<AnimationCache> animations{};
};

Geometry load_geometry(const Resources& db, std::string layout = "m01aa");
// Model-local triangles of a hidden collision proxy, before placement.
std::vector<Position> collision_mesh(const Resources& db,const std::string& model,
                                     const std::string& label="hitbump");
void append_model(Geometry& scene,const Resources& db,const ModelSpec& model,Instance instance);
void append_models(Geometry& scene,const Resources& db,
                   const std::vector<std::pair<ModelSpec, Instance>>& models);
} // namespace k1
