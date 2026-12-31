// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace k1 {
class Resources;
struct Position { float x = 0, y = 0, z = 0; };

// Pose-transformed, Z-up world coordinates, ready for R32_UINT indexed draws.
// Visual geometry only. Walkability and collision require the WOK resources.
struct Geometry {
    std::vector<Position> vertices;
    std::vector<std::uint32_t> indices;
    std::size_t rooms = 0;
};

// Loading is atomic. A missing room or invalid stream fails the whole layout.
Geometry load_geometry(const Resources& db, std::string layout = "m01aa");
} // namespace k1
