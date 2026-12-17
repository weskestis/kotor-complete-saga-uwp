// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Room.hpp"
#include <memory>

namespace saga {
// Area WOK vertices already include the room placement. Optional bounds include
// non-walkable faces, for alignment with the complete MDL collision geometry.
std::vector<WalkTriangle> decodeWalkmesh(const std::vector<std::uint8_t>& wok,
                                        Vec3* low=nullptr, Vec3* high=nullptr);

class RoomWalker {
public:
    // Build the collision index once when loading the room. Instances can
    // share its immutable data, while each gets independent camera state.
    void reset(const std::vector<WalkTriangle>& walk,std::size_t startingFaces=0);
    void restart() noexcept;
    // Set a grounded checkpoint. A rejected checkpoint leaves the camera intact.
    bool place(Vec3 feet,float yaw,float pitch=0.f) noexcept;
    void step(float seconds, float strafe, float forward, float lookX, float lookY, bool sprint);
    Vec3 eye() const noexcept {return {feet_.x,feet_.y,feet_.z+1.62f};}
    float yaw() const noexcept {return yaw_;}
    float pitch() const noexcept {return pitch_;}
private:
    friend class Navigation;
    bool settle(Vec3& point,float margin,bool slide) const noexcept;
    Vec3 approach(Vec3 target,Vec3 seed) const noexcept;
    bool trace(Vec3 from,Vec3 to) const noexcept;
    struct Mesh;
    std::shared_ptr<const Mesh> mesh_;
    Vec3 feet_{};
    float yaw_{}, pitch_{};
};
}
