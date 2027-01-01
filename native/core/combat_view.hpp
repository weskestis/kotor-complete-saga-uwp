// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "geometry.hpp"
#include <map>
namespace k1 {
class Campaign;
class WalkMesh;
class CombatView {
public:
    void prepare(const Resources& db,Geometry& area,const std::vector<ModelSpec>& specs,
                 const std::vector<std::uint32_t>& actors={});
    void strike(std::uint32_t attacker,std::uint32_t target,int result,bool ranged,bool offhand,double now);
    void visual(std::uint32_t target,int effect,float duration,double now,std::uint32_t source=0);
    void visual_at(Position point,int effect,float duration,double now);
    void cast(std::uint32_t actor,std::uint32_t target,int spell,Position destination,double now);
    void lightsaber(std::uint32_t actor,bool overrideActive,bool powered=true,bool transition=false);
    std::string footstep(int appearance,int surface,unsigned step) const;
    void pose(Campaign& game,Geometry& area,const std::vector<std::uint32_t>& actors,
              const std::vector<ModelSpec>& specs,const WalkMesh* floor=nullptr);
private:
    struct BladeOverride {
        bool enabled=false,powered=false,transition=false,pending=false;
    };
    std::map<std::uint32_t,BladeOverride> blades_;
    struct State;
    std::shared_ptr<State> state_;
};
} // namespace k1
