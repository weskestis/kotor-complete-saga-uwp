// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Room.hpp"
#include "GameFiles.hpp"

namespace saga {
struct ActorPose {
    std::string model;
    Vec3 position;
    float yaw{}; // Clockwise radians from +Y.
};
// The original indices in poses are preserved for the renderer, including
// invisible waypoints and trigger volumes (empty model strings).
void appendActors(Room& room,const GameFiles& files,const std::vector<ActorPose>& poses);
}
