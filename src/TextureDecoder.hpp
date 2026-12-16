// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>

namespace saga {

// Row-major, top-left origin. Keep straight alpha intact for material masks.
struct TextureImage {
    unsigned width{}, height{};
    std::vector<std::uint8_t> rgba;
};

// Decode the base image of a PC TPC or TGA. Invalid or unsupported images
// raise std::runtime_error. Each axis is limited to 4096 for this preview.
TextureImage decodeTexture(const std::vector<std::uint8_t>& bytes, bool tpc);

} // namespace saga
