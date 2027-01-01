// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "geometry.hpp"
#include <memory>

namespace k1 {
class WalkMesh {
public:
    // Input/output is a foot position in world coordinates, not an eye point.
    // snap finds the nearest floor at XY. move slides along walls and can
    // consume only part of a move. False leaves the input exactly unchanged.
    bool snap(Position& feet) const;
    bool move(Position& feet, float dx, float dy) const;
    // WOK surfacemat row under these feet, or -1 outside the walkable area.
    int surface(Position feet) const;
    std::size_t count() const noexcept;

private:
    struct Mesh;
    std::shared_ptr<const Mesh> mesh_;
    friend WalkMesh load_walk(const Resources&, std::string);
};

WalkMesh load_walk(const Resources& db, std::string layout = "m01aa");
} // namespace k1
