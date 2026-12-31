// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ncs.hpp"
#include <random>

namespace k1::ncs {
// The caller owns the random state, including when saving and reloading a game.
// Return false for commands that need a world, other services or game state.
bool utility(const Call& call, Value& out, std::mt19937& rng, const Resources& db, unsigned minutes_per_hour = 2);
}

