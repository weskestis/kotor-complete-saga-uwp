// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Room.hpp"
#include "GameFiles.hpp"
#include <cstddef>
#include <filesystem>

namespace saga {
struct RoomLoad {
    Room room;
    std::size_t index{}, count{};
    std::string warning;
    std::size_t areaRooms{1};
};

// game is 1 or 2. Indices wrap within that game's sorted list of complete
// room triples. direction < 0 skips broken uploads backwards, otherwise
// forwards. Throws std::runtime_error if no usable room can be loaded.
RoomLoad loadRoom(const GameFiles& gameFiles, unsigned game, int index, int direction=1);
RoomLoad loadRoom(const std::filesystem::path& localState, unsigned game, int index, int direction=1);
}
