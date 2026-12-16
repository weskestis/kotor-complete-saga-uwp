// SPDX-License-Identifier: GPL-3.0-or-later
#include "TextureDecoder.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <stdexcept>

using saga::decodeTexture;
using Byte = std::uint8_t;
using Bytes = std::vector<Byte>;

namespace {

Bytes tpc(unsigned w, unsigned h, Byte format, unsigned size, const Bytes& data) {
    Bytes bytes(128);
    for (unsigned i = 0; i < 4; ++i) bytes[i] = Byte(size >> (8 * i));
    bytes[8] = Byte(w); bytes[9] = Byte(w >> 8);
    bytes[10] = Byte(h); bytes[11] = Byte(h >> 8);
    bytes[12] = format;
    bytes[13] = 1;
    bytes.insert(bytes.end(), data.begin(), data.end());
    return bytes;
}

Bytes tga(Byte w, Byte h, Byte type, Byte depth, Byte flags, const Bytes& data) {
    Bytes bytes(18);
    bytes[2] = type;
    bytes[12] = w; bytes[14] = h;
    bytes[16] = depth; bytes[17] = flags;
    bytes.insert(bytes.end(), data.begin(), data.end());
    return bytes;
}

void rejects(const Bytes& bytes, bool isTpc = true) {
    try {
        decodeTexture(bytes, isTpc);
        assert(false && "Decoder accepted an invalid texture");
    } catch (const std::runtime_error& e) {
        assert(e.what()[0]);
    }
}

void testRawTpc() {
    const auto rgb = decodeTexture(tpc(1, 2, 2, 0, {1, 2, 3, 4, 5, 6}), true);
    assert(rgb.width == 1 && rgb.height == 2);
    assert(rgb.rgba == Bytes({4, 5, 6, 255, 1, 2, 3, 255}));
    const auto gray = decodeTexture(tpc(2, 1, 1, 0, {8, 210}), true);
    assert(gray.rgba == Bytes({8, 8, 8, 255, 210, 210, 210, 255}));
    auto raw = tpc(1, 1, 4, 0, {33, 77, 8, 0, 'T', 'X', 'I'});
    raw[13] = 0;
    assert(decodeTexture(raw, true).rgba == Bytes({33, 77, 8, 0}));
}

void testDxt1() {
    // One partial BC1 block, bottom row uses all four palette entries.
    auto bytes = tpc(4, 2, 2, 8, {0, 248, 31, 0, 0xe4, 0x55, 0, 0});
    const auto img = decodeTexture(bytes, true);
    assert(img.rgba == Bytes({
        0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255,
        255, 0, 0, 255, 0, 0, 255, 255, 170, 0, 85, 255, 85, 0, 170, 255}));
    bytes[13] = 2;
    bytes.insert(bytes.end(), 8, Byte(0xff));
    assert(decodeTexture(bytes, true).rgba == img.rgba);

    // A lower endpoint followed by a higher one enables BC1 transparency.
    const auto cutout = decodeTexture(tpc(2, 1, 2, 8, {0, 0, 224, 7, 14, 0, 0, 0}), true);
    assert(cutout.rgba == Bytes({0, 127, 0, 255, 0, 0, 0, 0}));

    // Four distinct blocks, clipping both right and top edges.
    const auto grid = decodeTexture(tpc(5, 5, 2, 32, {
        0, 248, 0, 0, 0, 0, 0, 0, 224, 7, 0, 0, 0, 0, 0, 0,
        31, 0, 0, 0, 0, 0, 0, 0, 255, 255, 0, 0, 0, 0, 0, 0}), true);
    assert(grid.rgba.size() == 100);
    assert(grid.rgba[2] == 255 && grid.rgba[16] == 255);
    assert(grid.rgba[80] == 255 && grid.rgba[97] == 255);
    for (std::size_t i = 3; i < grid.rgba.size(); i += 4) assert(grid.rgba[i] == 255);
}

void testDxt5() {
    // Each group of eight pixels selects alpha codes 0..7 in order.
    auto bytes = tpc(4, 4, 4, 16, {
        210, 0, 0x88, 0xc6, 0xfa, 0x88, 0xc6, 0xfa,
        0, 0, 255, 255, 255, 255, 255, 255});
    for (const auto& expected : {Bytes{210, 0, 180, 150, 120, 90, 60, 30},
                                 Bytes{0, 200, 40, 80, 120, 160, 0, 255}}) {
        bytes[128] = expected[0]; bytes[129] = expected[1];
        const auto img = decodeTexture(bytes, true);
        for (unsigned i = 0; i < 16; ++i) {
            const unsigned offset = 4 * ((3 - i / 4) * 4 + i % 4);
            assert(img.rgba[offset] == 170); // BC3 never uses BC1 transparency.
            assert(img.rgba[offset + 3] == expected[i % 8]);
        }
    }
}

void testTga() {
    auto rgb = tga(1, 2, 2, 24, 0, {'i', 'd', 3, 2, 1, 6, 5, 4});
    rgb[0] = 2;
    assert(decodeTexture(rgb, false).rgba == Bytes({4, 5, 6, 255, 1, 2, 3, 255}));
    auto rgba = tga(2, 1, 2, 32, 0x38, {1, 2, 3, 4, 5, 6, 7, 8});
    assert(decodeTexture(rgba, false).rgba == Bytes({7, 6, 5, 8, 3, 2, 1, 4}));
    auto packet = tga(2, 2, 10, 24, 0x20, {129, 3, 2, 1, 1, 4, 5, 6, 7, 8, 9});
    assert(decodeTexture(packet, false).rgba == Bytes({
        1, 2, 3, 255, 1, 2, 3, 255, 6, 5, 4, 255, 9, 8, 7, 255}));
    assert(decodeTexture(tga(1, 1, 3, 8, 0, {70}), false).rgba == Bytes({70, 70, 70, 255}));
    auto gray = tga(1, 2, 11, 8, 0, {129, 7});
    assert(decodeTexture(gray, false).rgba == Bytes({7, 7, 7, 255, 7, 7, 7, 255}));
    while (!packet.empty()) {
        packet.pop_back();
        rejects(packet, false);
    }
}

void testMalformed() {
    auto bytes = tpc(4, 4, 4, 16, Bytes(16));
    while (!bytes.empty()) {
        bytes.pop_back();
        rejects(bytes);
    }
    rejects(tpc(0, 4, 2, 0, {}));
    rejects(tpc(65535, 65535, 4, 0, {}));
    rejects(tpc(4097, 1, 1, 0, Bytes(4097)));
    rejects(tpc(1, 6, 2, 8, Bytes(48)));
    rejects(tpc(1, 1, 4, 0, {1, 2, 3}));
    rejects(tpc(1, 1, 12, 0, Bytes(4)));
    rejects(tpc(1, 1, 1, 8, Bytes(8)));
    rejects(tpc(4, 4, 2, 0xffffffffu, Bytes(8)));
    rejects(tpc(4, 4, 2, 7, Bytes(8)));
    rejects(tpc(4, 4, 2, 16, Bytes(16)));
    rejects(tga(1, 1, 11, 8, 0, {129, 5}), false);
    rejects(tga(2, 1, 10, 24, 0, {1, 1, 2, 3}), false);
    rejects(tga(1, 1, 2, 16, 0, {1, 2}), false);
    rejects(tga(1, 1, 2, 24, 0x40, {1, 2, 3}), false);
    auto mapped = tga(1, 1, 2, 24, 0, {1, 2, 3});
    mapped[1] = 1;
    rejects(mapped, false);
    mapped[1] = 0; mapped[0] = 255;
    rejects(mapped, false);
}

} // namespace

int main() {
    testRawTpc();
    testDxt1();
    testDxt5();
    testTga();
    testMalformed();
    std::cout << "TPC, BC1, BC3, raw and RLE TGA decoder tests passed\n";
}
