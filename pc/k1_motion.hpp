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

// On returning from dialogue, the third-person camera retains half the
// frame delta times the previous pitch error. Above two seconds the error
// grows on each update, flipping the camera into the floor or ceiling.
// Bound only the final pitch argument. EBX has its last use at this push
// and the caller restores its saved value before returning.
inline constexpr Word pitchPush=0x63bf4b;
template<class Memory>
inline bool pitchCall(Memory& m, Word start, Word length) {
    constexpr Word call=pitchPush-3, blend=0x63987d, half=0x73e9ac;
    return start==pitchPush && length==1 &&
        m.canRead(call,16) && m.canRead(blend,54) && m.canRead(half,4) &&
        m.readd(call)==0x535c52ff && m.readd(call+4)==0x70244c8d &&
        m.readd(call+8)==0xe8ce8b51 && m.readd(call+12)==0xffffd808 && // call 0x639760
        m.readd(blend)==0x0108aed8 && m.readd(blend+13)==0x48244cd8 &&
        m.readw(blend+31)==0x0dd8 && m.readd(blend+33)==half &&
        m.readd(blend+37)==0x010886d9 && m.readd(blend+43)==0x86d8e1d8 &&
        m.readd(half)==0x3f000000;
}

template<class Processor>
inline void limitPitch(Processor* cpu) {
    // Positive finite binary32 values only. Preserve negative values, NaNs,
    // infinities and every frame up to 100 ms bit for bit.
    auto& delta=cpu->reg[3].u32;
    if (delta>tenthBits && delta<0x7f800000u) delta=tenthBits;
}
}
