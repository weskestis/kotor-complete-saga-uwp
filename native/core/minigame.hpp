// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "geometry.hpp"
#include <memory>

namespace k1 {
class Campaign;

struct MiniView {
    Position eye{},aim{},up{0,0,1};
    float fov=65,near_clip=.1f,far_clip=2000;
    bool race=false;
    int hp=0,max_hp=0,enemies=0,gear=0;
    float speed=0,max_speed=0,seconds=0,progress=0;
    std::vector<Position> targets;
    std::string message,music;
};
class Minigame {
public:
    // Reopen after each module change. Normal areas leave the controller inactive.
    void open(Campaign& game);
    bool active() const noexcept {return static_cast<bool>(state_);}
    const MiniView& view() const;
    void append(Geometry& geometry);
    void pose(Geometry& geometry) const;
    // Stick axes range from -1 to +1, positive means right/up. Supply held fire.
    void tick(float dt,float horizontal,float vertical,bool fire);
private:
    struct State;
    std::shared_ptr<State> state_;
};
} // namespace k1
