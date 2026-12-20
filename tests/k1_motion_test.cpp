// SPDX-License-Identifier: GPL-2.0-or-later
// Deterministic mathematical regression for controller motion on slow frames.
// Simulates the linear velocity component used for a cardinal direction.
// Clipping, collisions and other interactions require a separate gameplay run.
#include "../pc/k1_motion.hpp"
#include <bit>
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
struct Motor {
    float acceleration, speed;
    float damping() const { return acceleration / std::max(1.8f, speed); }
    float force(float input, float velocity) const {
        return damping() * (speed * input - velocity);
    }
};
struct State {float velocity=0, position=0;};
State step(const Motor& m, State p, float previous, float current, float h) {
    // The controller interpolates the directional signal at the two half stages.
    float mid=(previous+current)*.5f;
    float v1=p.velocity, a1=m.force(previous,v1);
    float v2=v1+a1*h*.5f, a2=m.force(mid,v2);
    float v3=v1+a2*h*.5f, a3=m.force(mid,v3);
    float v4=v1+a3*h, a4=m.force(current,v4);
    return {p.velocity+h*(a1+2*(a2+a3)+a4)/6,
            p.position+h*(v1+2*(v2+v3)+v4)/6};
}
float gain(float k) { return 1-k*(1-k*(.5f-(k*(1-k*.25f))/6)); }
// An unrelated Wine process or a changed binary must never see a rewrite.
struct Guest {
    using Word=k1motion::Word;
    Word unavailable=0, changed=0;
    bool canRead(Word a,Word) const {return a!=unavailable;}
    Word readd(Word a) const {
        using namespace k1motion;
        if (a==changed) return 0;
        switch(a) {
        case compare+2: return one;
        case assign: return 0x302444c7;
        case assign+4: case one: return oneBits;
        case tenth: return tenthBits;
        case 0x63bf48: return 0x535c52ff;
        case 0x63bf4c: return 0x70244c8d;
        case 0x63bf50: return 0xe8ce8b51;
        case 0x63bf54: return 0xffffd808;
        case 0x63987d: return 0x0108aed8;
        case 0x63988a: return 0x48244cd8;
        case 0x63989e: return 0x73e9ac;
        case 0x6398a2: return 0x010886d9;
        case 0x6398a8: return 0x86d8e1d8;
        case 0x73e9ac: return 0x3f000000;
        default: assert(false); return 0;
        }
    }
    Word readw(Word a) const {
        if (a==0x63989c) return a==changed ? 0 : 0x0dd8;
        assert(a==k1motion::compare);return a==changed?0:0x05d9;
    }
};
static void cameraTest() {
    using namespace k1motion;
    Guest guest;
    assert(pitchCall(guest,pitchPush,1));
    assert(!pitchCall(guest,pitchPush+1,1) && !pitchCall(guest,pitchPush,2));
    for (auto a:{0x63bf48u,0x63987du,0x73e9acu}) {
        guest.unavailable=a;
        assert(!pitchCall(guest,pitchPush,1));
    }
    guest.unavailable=0;
    for (auto a:{0x63bf48u,0x63bf4cu,0x63bf50u,0x63bf54u,0x63987du,0x63988au,
                 0x63989cu,0x63989eu,0x6398a2u,0x6398a8u,0x73e9acu}) {
        guest.changed=a;
        assert(!pitchCall(guest,pitchPush,1));
    }
    struct CPU { struct { Word u32; } reg[8]; };
    auto apply=[](Word bits) {
        CPU cpu{};
        for (Word i=0;i<8;++i) cpu.reg[i].u32=i;
        cpu.reg[3].u32=bits;
        limitPitch(&cpu);
        for (Word i=0;i<8;++i) assert(i==3 || cpu.reg[i].u32==i);
        return cpu.reg[3].u32;
    };
    for (Word bits:{0u,1u,0x80000000u,0xbe800000u,0x7f800000u,0xff800000u,
                    0x7fc00001u,0xffc00001u,tenthBits-1,tenthBits})
        assert(apply(bits)==bits);
    for (Word bits:{tenthBits+1,oneBits,0x7f7fffffu}) assert(apply(bits)==tenthBits);
    for (int fps=10;fps<=240;++fps) {
        const auto bits=std::bit_cast<Word>(1.f/fps);
        assert(apply(bits)==bits);
    }
    // The captured Vek exit started at 0 degrees with an 83 degree target.
    constexpr float target=83.f;
    float pitch=0;
    for (float dt:{2.691565f,3.705093f,3.960691f,3.227485f,3.602661f}) {
        float h=std::bit_cast<float>(apply(std::bit_cast<Word>(dt)));
        const float next=target+(pitch-target)*h*.5f;
        assert(next>=78.f && next>=pitch && next<=target);
        pitch=next;
    }
    assert(target-pitch<.001f);
    std::printf("Camera pitch guard and dialogue exit replay passed\n");
}
int main(){
    using namespace k1motion;
    cameraTest();
    Guest guest;
    auto cmp=[&] {return operand(guest,compare,compare+6,one);};
    auto cap=[&] {return operand(guest,assign,assign+8,oneBits);};
    assert(cmp()==tenth && cap()==tenthBits);
    assert(operand(guest,compare+1,compare+6,one)==one);
    assert(operand(guest,assign,assign+7,oneBits)==oneBits);
    assert(operand(guest,assign,assign+8,oneBits+1)==oneBits+1);
    for(auto a:{compare,one,tenth}) {
        guest.unavailable=a;
        assert(cmp()==one && cap()==oneBits);
    }
    guest.unavailable=0;
    for(auto a:{compare,compare+2,assign,assign+4,one,tenth}) {
        guest.changed=a;
        assert(cmp()==one && cap()==oneBits);
    }
    guest.changed=0;
    constexpr Motor normal{50,5.4f};
    const float maxStep=std::bit_cast<float>(cap());
    assert(maxStep==.1f);
    assert(gain(.300f*normal.damping())<1 && gain(.301f*normal.damping())>1);
    constexpr Motor slowest{50,1.8f};
    assert(gain(.100f*slowest.damping())<1);
    assert(gain(.150f*slowest.damping())>1);
    std::printf("worst-case gain for 100 ms %.4f, for 150 ms %.4f\n",
                gain(.100f*slowest.damping()),gain(.150f*slowest.damping()));
    for(float dt:{1.f/60,1.f/30,.1f,.2f,.28f,.38f,.44f,.516f,1.f}) {
        const State raw=step(normal,{},1,1,dt);
        const State limited=step(normal,{},1,1,std::min(dt,maxStep));
        std::printf("held forward dt=%7.4f s, residual gain %8.3f, original %10.3f m/s, limited %6.3f m/s\n",dt,gain(dt*normal.damping()),raw.velocity,limited.velocity);
        assert(limited.velocity>=0 && limited.velocity<=normal.speed);
        if(dt<=maxStep) assert(raw.velocity==limited.velocity && raw.position==limited.position);
        if(dt>.301f) assert(raw.velocity<0);
    }
    // Replay a long-frame cadence from two held inputs, without collisions.
    constexpr float trace[]{.516f,1.246f,.993f,.440f,.439f,.279f,.382f};
    const std::array<Motor,6> profiles{{normal,{50,3.2f},{50,1.8f},{15,1.8f},{5,1.25f},{5,1.5f}}};
    for(auto m:profiles) {
        float bound=0;
        for(int i=1;i<=5000;++i) {
            float h=std::min(i*.001f,maxStep);
            float g=gain(m.damping()*h);
            assert(g>=0 && g<1);
            bound=std::max(bound,g);
            for(float input:{-1.f,0.f,1.f}) {
                State s=step(m,{},input,input,h);
                assert(s.velocity*input>=0 && std::abs(s.velocity)<=m.speed);
                assert(s.position*input>=0 && std::abs(s.position)<=m.speed*h);
            }
        }
        for(int direction : {-1,1}) {
            State replay{};
            for (int i=0; i<7; ++i) {
                const State before=replay;
                const float prior = i>0 && i!=3 ? float(direction) : 0.f;
                const float now = i==2 || i==6 ? 0.f : float(direction);
                replay=step(m,replay,prior,now,std::min(trace[i],maxStep));
                assert(replay.velocity*direction >= -1e-5f);
                assert((replay.position-before.position)*direction >= -1e-5f);
                assert(std::abs(replay.velocity)<=m.speed*1.001f);
            }
            State position{};
            for(int cycle=0;cycle<200;++cycle) {
                for(float h:trace) {
                    auto before=position;
                    position=step(m, position, direction, direction, std::min(h,maxStep));
                    assert(position.velocity * direction>=0 && std::abs(position.velocity)<=m.speed*1.001f);
                    assert((position.position-before.position)*direction>=0);
                }
            }
            for(float h:trace) {
                auto before=position;
                position=step(m, position, 0, 0, std::min(h,maxStep));
                assert(position.velocity * direction>=0 && std::abs(position.velocity)<=std::abs(before.velocity));
            }
        }
        std::printf("accel %.1f, speed %.2f, max gain %.5f over dt = 1 to 5000 ms, trace passed\n",m.acceleration,m.speed,bound);
    }
}
