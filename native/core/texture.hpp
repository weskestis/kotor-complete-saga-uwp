// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace k1 {
class Resources;
enum class PixelFormat { RGBA, BC1, BC3 };
enum class Blend { Opaque, Alpha, Add, Cutout };

// Slice-major, then largest to smallest mipmap. PC material UVs and native
// texture storage both use a bottom-left origin. No lossy recompression.
struct Texture {
    std::uint32_t width=0, height=0, levels=1, slices=1, fps=0;
    PixelFormat format=PixelFormat::RGBA;
    Blend blend=Blend::Opaque;
    bool cube=false, clamp=false, decal=false;
    std::string environment;
    std::vector<std::uint8_t> pixels;
    std::string bump{};
    float waterAlpha=-1,bumpScale=1;

    std::uint32_t pitch(std::uint32_t w) const {
        return format==PixelFormat::RGBA ? w*4 : ((w+3)/4)*(format==PixelFormat::BC1 ? 8 : 16);
    }
    std::uint32_t rows(std::uint32_t h) const {
        return format==PixelFormat::RGBA ? h : (h+3)/4;
    }
};

Texture read_tpc(const std::vector<std::uint8_t>& bytes);
Texture read_tga(const std::vector<std::uint8_t>& bytes);

// One index per load. Only an active area's referenced payloads enter memory.
class TextureSource {
public:
    explicit TextureSource(const Resources& db, bool gui=false);
    Texture find(std::string ref);
    bool has(std::string ref) const;
    std::size_t size() const noexcept { return index_.size(); }
private:
    struct Entry { std::uint32_t offset, size; bool tpc; };
    const Resources& db_;
    std::ifstream file_;
    std::map<std::string, Entry> index_;
    std::map<std::string, std::filesystem::path> overrides_;
};
} // namespace k1
