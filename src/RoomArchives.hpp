// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "GameFiles.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace saga {
struct RoomArchiveData;

struct ArchiveRoom {
    std::string name;
    // LYT positions translate room geometry. WOK vertices are already in world space.
    bool hasLayout{};
    float x{}, y{}, z{};
    std::shared_ptr<const RoomArchiveData> refs;
};

struct RoomBytes {
    std::vector<std::uint8_t> mdl, mdx, wok;
};

// No KEY or no complete triplets is an empty catalog. Corrupt KEYs throw.
// Scan reads indices and optional LYT records only. Models are loaded on selection.
std::vector<ArchiveRoom> findArchiveRooms(const GameFiles& files);
std::vector<ArchiveRoom> findArchiveRooms(const std::filesystem::path& gameRoot);
RoomBytes readArchiveRoom(const ArchiveRoom& entry);
}
