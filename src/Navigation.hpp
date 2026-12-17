// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Room.hpp"
#include <memory>

namespace saga {
// Immutable after build. Coordinates use the floor at the actor's feet, in metres.
class Navigation {
public:
    void build(const std::vector<WalkTriangle>& walk);
    // Returns a route including both endpoints. For an obstructed target or
    // another island of floor the last point is the closest reachable approach.
    std::vector<Vec3> route(Vec3 start,Vec3 end) const;
    Vec3 nearest(Vec3 point) const;
private:
    struct Graph;
    std::shared_ptr<const Graph> graph_;
};
}
