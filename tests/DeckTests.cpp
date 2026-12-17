// SPDX-License-Identifier: GPL-3.0-or-later
#include "Deck.hpp"
#include "RoomWalk.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <iostream>
using namespace saga;
int main() {
    auto room=makeDeck();
    assert(room.builtin && !room.walk.empty() && !room.parts.empty());
    for(const auto& p:room.parts) {
        assert(!p.indices.empty() && p.indices.size()%3==0);
        for(auto i:p.indices)assert(i<p.vertices.size());
        for(const auto& v:p.vertices) {
            auto n=v.normal;
            assert(std::isfinite(v.position.x+v.position.y+v.position.z));
            assert(std::abs(n.x*n.x+n.y*n.y+n.z*n.z-1)<0.0001f);
        }
    }
    for(int fps:{30,60,120}) {
        RoomWalker w; w.reset(room.walk);
        auto start=w.eye();
        auto go=[&](float s,float f,float seconds) {
            for(int i=0;i<int(fps*seconds);++i)w.step(1.f/fps,s,f,0,0,false);
        };
        assert(start.y<-4 && start.y>-5 && std::abs(start.x)<.5f);
        go(0,1,2);
        assert(w.eye().y>-.1f && w.eye().y<.1f); // contact at navigation table
        go(1,0,.6f);go(0,1,3);
        assert(w.eye().y>7 && w.eye().y<7.52f);
        w.restart(); go(0,-1,4); // through the hatch, up to engine bank
        assert(w.eye().y < -12 && w.eye().y > -12.31f);
        go(0,1,3);assert(w.eye().y>-3.3f && w.eye().y<-2.9f);
        w.restart(); go(1,0,1.3f);go(0,1,2.5f); // starboard console
        assert(w.eye().y>.4f && w.eye().y<.6f);
        w.restart();go(-1,0,1.6f);go(0,1,2.5f);
        assert(w.eye().y>.4f && w.eye().y<.6f);
    }
    std::cout<<"Deck geometry, table, both consoles, window and hatch traversal passed at 30/60/120 FPS\n";
}
