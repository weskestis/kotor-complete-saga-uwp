// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "geometry.hpp"
#include "resources.hpp"

namespace k1 {
class Campaign;
struct Entity;

// Read once per installation. A model identity only changes when equipment,
// appearance or alignment changes. Animation, facing and location are separate.
class Appearance {
public:
    explicit Appearance(const Resources& db);
    ModelSpec model(const Campaign& game,const Entity& e) const;
    int player(int class_id,int gender,int face_index=0) const;
    int portraits(int gender) const;
private:
    const Resources& db_;
    TwoDA actors_, heads_, portraits_, doors_, tile_doors_, props_, items_;
    TextureSource textures_;
    bool exists(const std::string& model) const;
    std::string weapon(int type,int variation) const;
    std::string skin(const std::string& root,int variation) const;
};
} // namespace k1
