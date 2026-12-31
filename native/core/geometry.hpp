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
struct Position { float x = 0, y = 0, z = 0; };
struct Surface {
    Position normal{};
    float u=0, v=0, lightU=0, lightV=0;
};
struct Instance {
    Position origin{};
    float yaw=0; // Radians from +Y toward +X. Actors face +Y at rest.
    bool visible=true;
    float lift=0; // Local Z offset for vertically sliding doors.
    std::string clip{}; // Empty selects the model's idle animation.
    float clipTime=-1; // Seconds. A negative value follows the render clock.
    bool loop=true;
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
void append_model(Geometry& scene,const Resources& db,const ModelSpec& model,Instance instance);
void append_models(Geometry& scene,const Resources& db,
                   const std::vector<std::pair<ModelSpec, Instance>>& models);
} // namespace k1
