// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "movement.hpp"
namespace k1 {
class Campaign;
// Owned by the active session. Reattach when replacing the walkmesh.
class Navigation {
    struct State;
    std::shared_ptr<State> state_;
public:
    void attach(Campaign& game,const WalkMesh& walk,const Movement& movement);
};
} // namespace k1
