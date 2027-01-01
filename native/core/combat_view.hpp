// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "geometry.hpp"
namespace k1 {
class Campaign;
class CombatView {
public:
    void prepare(const Resources& db,Geometry& area,const std::vector<ModelSpec>& specs);
    void strike(std::uint32_t attacker,std::uint32_t target,int result,bool ranged,bool offhand,double now);
    void visual(std::uint32_t target,int effect,float duration,double now);
    void visual_at(Position point,int effect,float duration,double now);
    void pose(const Campaign& game,Geometry& area,const std::vector<std::uint32_t>& actors,
              const std::vector<ModelSpec>& specs);
private:
    struct State;
    std::shared_ptr<State> state_;
};
} // namespace k1
