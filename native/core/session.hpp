#pragma once
#include "catalog.hpp"
#include "geometry.hpp"
#include "module.hpp"
#include "walk.hpp"
namespace k1 {
struct Session {
    Rules rules;
    Module area;
    Geometry geometry;
    WalkMesh walk;
    std::size_t keys=0, choice=0, selected=0;
    Character hero;
    void choose(std::size_t slot);
    void reset_skills();
};
Session load_session(const std::filesystem::path& root);
} // namespace k1
