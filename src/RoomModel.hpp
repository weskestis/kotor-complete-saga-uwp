// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Room.hpp"

namespace saga {
// Geometry-only bounds of the embedded AABB walkmesh in room model space,
// including non-walkable surfaces. Used for matching a world-space WOK.
struct ModelWalkBounds { Vec3 low,high; bool valid{}; };

// Append the visible, static parts of a binary PC model. Existing room parts
// and collision geometry are preserved. Offsets from the LYT are applied later.
void decodeRoomModel(Room& room, const std::vector<std::uint8_t>& mdl,
                     const std::vector<std::uint8_t>& mdx, bool kotor2,
                     ModelWalkBounds* bounds=nullptr);
}
