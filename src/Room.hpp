// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "TextureDecoder.hpp"
#include <cstdint>
#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace saga {
// All geometry is in metres. Z points up, Y points forward at yaw zero.
struct Vec3 { float x{},y{},z{}; };
struct WalkTriangle { Vec3 a,b,c; };
struct RoomVertex {
    Vec3 position,normal;
    float u{},v{};
    std::uint32_t color{0xffffff}; // 0xRRGGBB
    float material{};
};
struct ActorState {
    bool visible{true};
    Vec3 offset{};
    float turn{}; // Additional clockwise yaw in radians.
    float flash{}; // Hit feedback [0,1], firing feedback [-1,0].
};
struct ActorMotion {
    // Each sample contains two RGBA16_SNORM texels per vertex. XYZ is
    // displacement in units of 4 m, then a unit normal in model space.
    std::uint32_t frames{};
    float duration{};
    std::vector<std::int16_t> samples;
};
struct RoomPart {
    std::string texture;
    std::vector<RoomVertex> vertices;
    std::vector<std::uint32_t> indices;
    int actor{-1};
    Vec3 pivot{};
    float yaw{};
    std::shared_ptr<const ActorMotion> motion{};
};
struct Room {
    std::string name;
    std::vector<RoomPart> parts;
    std::vector<WalkTriangle> walk;
    std::unordered_map<std::string,TextureImage> textures;
    bool builtin{false};
    std::size_t startingFaces{}; // Leading floor triangles for the selected room
};
}
