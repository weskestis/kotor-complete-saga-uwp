// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <iosfwd>
#include <string>
#include <vector>

namespace saga {

struct TextureEntry {
    std::string name; // Display label (ResRef without extension), never a path.
    bool tpc{};
    std::uint32_t offset{};
    std::uint32_t size{};
};

// Use a seekable binary stream. Indexing reads only the ERF V1.0 header
// and tables. A valid pack with no TPC or TGA resources returns an empty list.
std::vector<TextureEntry> readTextureIndex(std::istream& input);

// Read one selected resource. Recheck bounds in case the file was replaced.
std::vector<std::uint8_t> readTexture(std::istream& input, const TextureEntry& entry);

} // namespace saga
