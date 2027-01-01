// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "walk.hpp"
namespace k1 {
struct Footprint;
struct CameraFrame {
    Position eye{};
    float yaw=0,pitch=0;
};
struct Blocker {
    Position origin{};
    float yaw=0,halfWidth=.25f,halfDepth=.25f,height=1.8f;
    bool round=false;
    std::shared_ptr<const Footprint> shape{};
    std::uint32_t owner=0;
    bool valid() const noexcept { return halfWidth>0 && halfDepth>0 && height>0; }
};

class Movement {
public:
    // Build once after loading the level and attaching its models.
    void rebuild(const Geometry&,const Resources* db=nullptr);
    // Repopulate for active, solid instances. Omit self and opened doors.
    std::vector<Blocker> blockers;
    Blocker obstacle(const Geometry&,std::size_t object,bool round=false) const;
    bool move(const WalkMesh&,Position& feet,float dx,float dy) const;
    // Camera focus and desired eye are world points. Clearance is in metres.
    Position camera(Position focus, Position desired,float clearance=.14f) const;
    CameraFrame follow(const Geometry&,Position feet,float height,float yaw,float pitch) const;
    CameraFrame portrait(Position feet,float height,float facing) const;
    CameraFrame observer(Position marker,Position feet,float height,float facing) const;
    bool visible(Position from,Position to) const;
private:
    struct Index;
    std::shared_ptr<const Index> index_;
};
} // namespace k1
