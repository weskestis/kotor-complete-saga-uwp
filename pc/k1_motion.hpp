// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace k1motion {
// The English GOG 1.03 build limits a *single* run/walk integration to
// one second. At that step size a held direction can generate a huge
// velocity of the opposite sign. Use the game's existing 0.1f constant
// for both the threshold and result, only while translating the two
// operands in the local movement controller. No change to the EXE,
// guest memory, clocks, cinematics, creature AI or combat timers.
using Word=std::uint32_t;
inline constexpr Word compare=0x679940, assign=0x679960;
inline constexpr Word one=0x73d764, tenth=0x73e798, oneBits=0x3f800000, tenthBits=0x3dcccccd;

template<class Memory>
inline Word operand(Memory& m, Word start, Word end, Word value) {
    const bool limit=start==compare && end==compare+6 && value==one;
    const bool result=start==assign && end==assign+8 && value==oneBits;
    if (!limit && !result) return value;
    // The launcher already verifies the game. Check the mapped code and
    // both constants too, so other Wine processes are left alone.
    if (!m.canRead(compare,40) || !m.canRead(one,4) || !m.canRead(tenth,4) ||
        m.readw(compare)!=0x05d9 || m.readd(compare+2)!=one ||
        m.readd(assign)!=0x302444c7 || m.readd(assign+4)!=oneBits ||
        m.readd(one)!=oneBits || m.readd(tenth)!=tenthBits) return value;
    return limit ? tenth : tenthBits;
}
}
