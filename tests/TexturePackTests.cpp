// SPDX-License-Identifier: GPL-3.0-or-later
#include "TexturePack.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {

void put32(std::string& data, std::size_t pos, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) data.at(pos + i) = static_cast<char>(value >> (8 * i));
}

// Include table padding, a non-texture and two out-of-order resources.
std::string makePack() {
    std::string data(304, '\0');
    data.replace(0, 8, "ERF V1.0");
    put32(data, 16, 3);
    put32(data, 24, 168);
    put32(data, 28, 248);

    data.replace(168, 16, "abcdefghijklmnop");
    put32(data, 184, 2);
    put32(data, 188, 3007);
    put32(data, 212, 2010); // Unrelated resource
    data.replace(216, 3, "Sky");
    put32(data, 232, 1);
    put32(data, 236, 3);

    put32(data, 248, 272);
    put32(data, 252, 1);
    put32(data, 256, 280);
    put32(data, 260, 2);
    put32(data, 264, 300);
    put32(data, 268, 4);
    data.replace(280, 2, "AB");
    data.replace(300, 4, "\0XYZ", 4);
    return data;
}

struct CountReads : std::stringbuf {
    explicit CountReads(const std::string& data) : std::stringbuf(data) {}
    std::streamsize bytes{};
    std::streamsize xsgetn(char* dst, std::streamsize n) override {
        bytes += n;
        return std::stringbuf::xsgetn(dst, n);
    }
};

template<class Func>
void expectError(Func action) {
    try {
        action();
        assert(false && "Expected a texture pack error");
    } catch (const std::runtime_error& e) {
        assert(*e.what());
    }
}

} // namespace

int main() {
    using namespace saga;
    CountReads file(makePack());
    std::istream input(&file);
    const auto entries = readTextureIndex(input);
    assert(entries.size() == 2);
    assert(file.bytes == 160 + 3 * (24 + 8)); // No payload reads during indexing.
    assert(entries[0].name == "abcdefghijklmnop" && entries[0].tpc);
    assert(entries[1].name == "Sky" && !entries[1].tpc);
    assert(readTexture(input, entries[0]) == std::vector<std::uint8_t>({0, 'X', 'Y', 'Z'}));
    assert(readTexture(input, entries[1]) == std::vector<std::uint8_t>({'A', 'B'}));
    assert(file.bytes == 160 + 3 * (24 + 8) + 6);

    auto data = makePack();
    put32(data, 188, 2010);
    put32(data, 236, 2010);
    std::istringstream other(data);
    assert(readTextureIndex(other).empty());
    data[168] = '\n';
    put32(data, 188, 3007);
    other.str(data);
    assert(readTextureIndex(other).front().name == "?bcdefghijklmnop");
    put32(data, 16, 0);
    other.str(data);
    assert(readTextureIndex(other).empty());

    // Every truncated prefix misses at least one required byte.
    data = makePack();
    for (std::size_t n = 0; n < data.size(); ++n) {
        std::istringstream truncated(data.substr(0, n));
        expectError([&] { readTextureIndex(truncated); });
    }
    auto badField = [](std::size_t pos, std::uint32_t value) {
        auto invalid = makePack();
        put32(invalid, pos, value);
        std::istringstream stream(invalid);
        expectError([&] { readTextureIndex(stream); });
    };
    badField(0, 0);  // Signature
    badField(4, 0);  // Version
    badField(16, 0xffffffffu);
    badField(24, 12); // Header overlap
    badField(28, 230); // Table overlap
    badField(28, 0xfffffff8u);
    badField(184, 3); // Invalid resource ID
    badField(264, 166); // Overlaps the start of the key list
    badField(264, 269); // Overlaps the end of the resource list
    badField(264, 0xfffffffeu);
    badField(268, 0);
    badField(268, 0xffffffffu);

    std::istringstream replaced(data.substr(0, 300));
    expectError([&] { readTexture(replaced, entries[0]); });
    expectError([&] { readTexture(input, {"huge", true, 0, 0xffffffffu}); });
    expectError([&] { readTexture(input, {"empty", false, 0, 0}); });
    expectError([&] { readTexture(input, {"overflow", false, 0xfffffff0u, 32}); });
    std::cout << "ERF texture indexing and bounded reads passed\n";
}
