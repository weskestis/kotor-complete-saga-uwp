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
        default: assert(false); return 0;
        }
    }
    Word readw(Word a) const { assert(a==k1motion::compare);return a==changed?0:0x05d9; }
};
int main(){
    using namespace k1motion;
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
