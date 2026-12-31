// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "texture.hpp"
namespace k1 {
// D2D expects premultiplied top-to-bottom BGRA. Only UI bitmaps need this
// conversion. The 3D scene samples native block-compressed textures.
std::vector<std::uint8_t> bitmap_pixels(const Texture& t);
}
