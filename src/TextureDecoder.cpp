// SPDX-License-Identifier: GPL-3.0-or-later
#include "TextureDecoder.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>

namespace saga {
namespace {

using Byte = std::uint8_t;
using Bytes = std::vector<Byte>;
using Color = std::array<Byte, 4>;

unsigned read16(const Byte* p) {
    return p[0] | (unsigned(p[1]) << 8);
}

std::uint32_t read32(const Byte* p) {
    return read16(p) | (read16(p + 2) << 16);
}

void checkSize(unsigned w, unsigned h) {
    if (!w || !h) throw std::runtime_error("Empty texture dimensions");
    if (w > 4096 || h > 4096) throw std::runtime_error("Texture exceeds the 4096 x 4096 preview limit");
}

void put(TextureImage& out, unsigned x, unsigned y, const Color& color) {
    std::copy(color.begin(), color.end(), out.rgba.data() + 4 * (y * out.width + x));
}

Color rgb565(unsigned bits) {
    const unsigned r = bits >> 11;
    const unsigned g = (bits >> 5) & 63;
    const unsigned b = bits & 31;
    return {Byte((r << 3) | (r >> 2)), Byte((g << 2) | (g >> 4)),
            Byte((b << 3) | (b >> 2)), 255};
}

// DXT5 always uses four colors, irrespective of the order of the endpoints.
std::array<Color, 4> colorTable(const Byte* p, bool dxt5) {
    const unsigned a = read16(p), b = read16(p + 2);
    std::array<Color, 4> table{rgb565(a), rgb565(b), Color{0, 0, 0, 255}, Color{}};
    if (dxt5 || a > b) {
        for (unsigned c = 0; c < 3; ++c) {
            table[2][c] = Byte((2 * table[0][c] + table[1][c]) / 3);
            table[3][c] = Byte((table[0][c] + 2 * table[1][c]) / 3);
        }
        table[3][3] = 255;
    } else {
        for (unsigned c = 0; c < 3; ++c)
            table[2][c] = Byte((table[0][c] + table[1][c]) / 2);
        // Entry 3 stays transparent black in BC1's three-color mode.
    }
    return table;
}

std::array<Byte, 8> alphaTable(Byte a, Byte b) {
    // When a <= b the last two codes are reserved for zero and one.
    std::array<Byte, 8> table{a, b, 0, 0, 0, 0, 0, 255};
    const unsigned steps = a > b ? 7 : 5;
    for (unsigned n = 1; n < steps; ++n)
        table[n + 1] = Byte(((steps - n) * a + n * b + steps / 2) / steps);
    return table;
}

void decodeBlock(TextureImage& out, unsigned x, unsigned y, const Byte* p, bool dxt5) {
    std::array<Byte, 8> alpha{};
    std::uint64_t selectors = 0;
    if (dxt5) {
        alpha = alphaTable(p[0], p[1]);
        for (unsigned i = 0; i < 6; ++i)
            selectors |= std::uint64_t(p[2 + i]) << (8 * i);
        p += 8;
    }
    const auto colors = colorTable(p, dxt5);
    const auto indices = read32(p + 4);
    for (unsigned dy = 0; dy < 4 && y + dy < out.height; ++dy) {
        for (unsigned dx = 0; dx < 4 && x + dx < out.width; ++dx) {
            const unsigned i = dy * 4 + dx;
            Color color = colors[(indices >> (2 * i)) & 3];
            if (dxt5) color[3] = alpha[(selectors >> (3 * i)) & 7];
            put(out, x + dx, out.height - 1 - (y + dy), color);
        }
    }
}

// PC TPC layout as documented by reone's TpcReader. Both raw pixels and
// compressed blocks start at the bottom left. Mip levels and TXI follow.
TextureImage decodeTpc(const Bytes& bytes) {
    constexpr unsigned header = 128;
    if (bytes.size() < header) throw std::runtime_error("Incomplete TPC header");
    const Byte* p = bytes.data();
    const auto declared = read32(p);
    const unsigned w = read16(p + 8), h = read16(p + 10), format = p[12];
    checkSize(w, h);
    if (h == w * 6) throw std::runtime_error("Cube map preview is unsupported");
    p += header;
    const std::size_t available = bytes.size() - header;
    TextureImage out{w, h, {}};
    if (declared) {
        if (format != 2 && format != 4) throw std::runtime_error("Unknown compressed TPC encoding");
        const bool dxt5 = format == 4;
        const unsigned blockSize = dxt5 ? 16 : 8;
        const unsigned required = ((w + 3) / 4) * ((h + 3) / 4) * blockSize;
        if (declared > available || declared < required)
            throw std::runtime_error("Incomplete TPC block data");
        if (declared > required && bytes[13] <= 1)
            throw std::runtime_error("Multi-frame or nonstandard TPC layout");
        out.rgba.resize(w * h * 4);
        for (unsigned y = 0; y < h; y += 4) {
            for (unsigned x = 0; x < w; x += 4) {
                decodeBlock(out, x, y, p, dxt5);
                p += blockSize;
            }
        }
    } else {
        if (format != 1 && format != 2 && format != 4)
            throw std::runtime_error("Unsupported raw TPC encoding");
        const unsigned channels = format == 2 ? 3 : format;
        if (w * h * channels > available) throw std::runtime_error("Incomplete TPC pixel data");
        out.rgba.resize(w * h * 4);
        for (unsigned y = 0; y < h; ++y) {
            for (unsigned x = 0; x < w; ++x) {
                const Color pixel = channels == 1 ? Color{p[0], p[0], p[0], 255} :
                    Color{p[0], p[1], p[2], channels == 4 ? p[3] : Byte(255)};
                put(out, x, h - 1 - y, pixel);
                p += channels;
            }
        }
    }
    return out;
}

TextureImage decodeTga(const Bytes& bytes) {
    if (bytes.size() < 18) throw std::runtime_error("Incomplete TGA header");
    const unsigned type = bytes[2], depth = bytes[16], flags = bytes[17];
    const unsigned w = read16(bytes.data() + 12), h = read16(bytes.data() + 14);
    checkSize(w, h);
    const bool gray = type == 3 || type == 11;
    const bool rle = type == 10 || type == 11;
    if (bytes[1] || (flags & 0xc0) || (!gray && type != 2 && type != 10))
        throw std::runtime_error("Unsupported TGA type or row layout");
    if (gray ? depth != 8 : (depth != 24 && depth != 32))
        throw std::runtime_error("TGA needs 8-bit gray, 24-bit RGB or 32-bit RGBA");

    std::size_t pos = 18 + bytes[0]; // Skip optional image ID.
    const unsigned step = depth / 8;
    const unsigned count = w * h;
    const unsigned minBytes = rle ? (count + 127) / 128 * (1 + step) : count * step;
    if (pos > bytes.size() || minBytes > bytes.size() - pos)
        throw std::runtime_error("Incomplete TGA pixel data");

    TextureImage out{w, h, Bytes(count * 4)};
    unsigned written = 0;
    while (written < count) {
        unsigned run = count;
        bool repeat = false;
        if (rle) {
            if (pos >= bytes.size()) throw std::runtime_error("Missing TGA packet");
            const Byte packet = bytes[pos++];
            repeat = (packet & 0x80) != 0;
            run = 1 + (packet & 0x7f);
            if (run > count - written) throw std::runtime_error("TGA packet overruns image");
        }
        const unsigned need = repeat ? step : step * run;
        if (need > bytes.size() - pos) throw std::runtime_error("Incomplete TGA packet");
        const Byte* p = bytes.data() + pos;
        for (unsigned i = 0; i < run; ++i, ++written) {
            const Color color = gray ? Color{p[0], p[0], p[0], 255} :
                Color{p[2], p[1], p[0], step == 4 ? p[3] : Byte(255)};
            const unsigned x = written % w, y = written / w;
            put(out, (flags & 0x10) ? w - 1 - x : x, (flags & 0x20) ? y : h - 1 - y, color);
            if (!repeat) p += step;
        }
        pos += need;
    }
    return out;
}

} // namespace

TextureImage decodeTexture(const std::vector<std::uint8_t>& bytes, bool tpc) {
    return tpc ? decodeTpc(bytes) : decodeTga(bytes);
}

} // namespace saga
