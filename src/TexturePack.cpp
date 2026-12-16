// SPDX-License-Identifier: GPL-3.0-or-later
#include "TexturePack.hpp"

#include <cstddef>
#include <cstring>
#include <istream>
#include <stdexcept>

namespace saga {
namespace {

// BioWare Aurora ERF V1.0, with the KotOR resource type numbers.
constexpr std::uint32_t headerSize = 160;
constexpr std::uint32_t keySize = 24;
constexpr std::uint32_t resourceSize = 8;
constexpr std::uint16_t typeTga = 3, typeTpc = 3007;
constexpr std::uint32_t maxEntries = 65536; // At most 2 MiB for both tables.
constexpr std::uint32_t maxTextureBytes = 96 * 1024 * 1024;

std::uint16_t little16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t little32(const std::uint8_t* p) {
    return little16(p) | (std::uint32_t{little16(p + 2)} << 16);
}

std::uint64_t fileLength(std::istream& input) {
    input.clear();
    input.seekg(0, std::ios::end);
    const std::streamoff end = input.tellg();
    if (end < 0) throw std::runtime_error("Cannot open or seek in the texture file.");
    return static_cast<std::uint64_t>(end);
}

void readAt(std::istream& input, std::uint32_t offset, std::uint8_t* data, std::size_t size) {
    input.seekg(offset, std::ios::beg);
    if (!input.read(reinterpret_cast<char*>(data), static_cast<std::streamsize>(size))) {
        throw std::runtime_error("Incomplete texture file. Check the upload.");
    }
}

struct Range {
    std::uint32_t offset;
    std::uint32_t size;

    std::uint64_t end() const { return std::uint64_t{offset} + size; }
    bool overlaps(Range other) const { return offset < other.end() && other.offset < end(); }
};

std::string displayName(const std::uint8_t* key) {
    std::string result;
    for (unsigned i = 0; i < 16 && key[i]; ++i) {
        result += key[i] >= 32 && key[i] <= 126 ? static_cast<char>(key[i]) : '?';
    }
    return result.empty() ? "(unnamed)" : result;
}

} // namespace

std::vector<TextureEntry> readTextureIndex(std::istream& input) {
    const auto length = fileLength(input);
    if (length < headerSize) throw std::runtime_error("Incomplete ERF header. Check the upload.");
    std::uint8_t header[headerSize];
    readAt(input, 0, header, sizeof header);
    if (std::memcmp(header, "ERF V1.0", 8) != 0) {
        throw std::runtime_error("Expected a PC ERF V1.0 texture pack.");
    }

    const auto count = little32(header + 16);
    if (!count) return {};
    if (count > maxEntries) throw std::runtime_error("ERF exceeds the 65536 resource limit.");
    const Range keys{little32(header + 24), count * keySize};
    const Range resources{little32(header + 28), count * resourceSize};
    if (keys.offset < headerSize || resources.offset < headerSize || keys.overlaps(resources) ||
        keys.end() > length || resources.end() > length) {
        throw std::runtime_error("ERF index is damaged or incomplete.");
    }

    std::vector<std::uint8_t> names(keys.size), locations(resources.size);
    readAt(input, keys.offset, names.data(), names.size());
    readAt(input, resources.offset, locations.data(), locations.size());
    std::vector<TextureEntry> result;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto* key = names.data() + i * keySize;
        const auto type = little16(key + 20);
        if (type != typeTpc && type != typeTga) continue;
        const auto id = little32(key + 16);
        if (id >= count) throw std::runtime_error("ERF texture has an invalid resource ID.");
        const auto* row = locations.data() + id * resourceSize;
        const Range payload{little32(row), little32(row + 4)};
        if (!payload.size || payload.offset < headerSize || payload.end() > length ||
            payload.overlaps(keys) || payload.overlaps(resources)) {
            throw std::runtime_error("ERF texture is damaged or incomplete. Check the upload.");
        }
        result.push_back({displayName(key), type == typeTpc, payload.offset, payload.size});
    }
    return result;
}

std::vector<std::uint8_t> readTexture(std::istream& input, const TextureEntry& entry) {
    if (entry.size > maxTextureBytes) throw std::runtime_error("Texture exceeds the 96 MiB limit.");
    if (!entry.size || Range{entry.offset, entry.size}.end() > fileLength(input)) {
        throw std::runtime_error("Texture is empty or incomplete. Check the upload.");
    }
    std::vector<std::uint8_t> bytes(entry.size);
    readAt(input, entry.offset, bytes.data(), bytes.size());
    return bytes;
}

} // namespace saga
