// SPDX-License-Identifier: GPL-2.0-or-later
#include "controls.hpp"
#include <cstdlib>
#include <iostream>
#include <utility>
#include <vector>

using namespace k1pad;
static void verify(bool ok) { if (!ok) std::abort(); }

int main() {
    Pad p;
    std::vector<std::pair<Action, bool>> events;
    auto emit=[&](Action key, bool down) { events.emplace_back(key,down); };
    auto expect=[&](Action key, bool down) {
        verify(!events.empty() && events.front()==std::make_pair(key,down));
        events.erase(events.begin());
    };
    p.axis(LY,-32000,emit); p.axis(LY,-11000,emit);
    p.axis(LY,32000,emit); p.axis(LY,0,emit);
    expect(KeyW,true); expect(KeyW,false); expect(KeyS,true); expect(KeyS,false);
    p.change(A,true,emit); p.axis(RTrigger,30000,emit); p.change(A,false,emit);
    verify(p.buttons.load()==1u);
    p.axis(RTrigger,0,emit);
    expect(Primary,true); expect(Primary,false);
    p.change(LS,true,emit); p.change(Up,true,emit);
    p.change(LS,false,emit); p.change(Up,false,emit);
    expect(KeyI,true); expect(KeyI,false);
    p.change(LS,true,emit);
    p.change(View,true,emit); p.change(View,false,emit);
    p.change(Menu,true,emit); p.change(Menu,false,emit);
    p.change(LS,false,emit);
    expect(F4,true); expect(F4,false); expect(F5,true); expect(F5,false);
    p.axis(LTrigger,28000,emit); p.axis(LX,31000,emit);
    expect(Secondary,true); expect(KeyD,true);
    p.reset(emit);
    expect(Secondary,false); expect(KeyD,false);
    verify(events.empty() && p.buttons.load()==0u);
    int dx,dy,x,y;
    p.warp(400,300,800,600);
    p.axis(RX,3800,emit);
    verify(!p.tick(1,800,600,dx,dy) && !p.tick(25,800,600,dx,dy));
    p.axis(RX,32767,emit);
    verify(p.tick(35,800,600,dx,dy) && dx>0 && dy==0);
    for (int t=45;t<2000;t+=10) p.tick(t,800,600,dx,dy);
    p.point(x,y); verify(x==799 && y==300);
    verify(p.tick(2005,800,600,dx,dy) && dx>0 && dy==0);
    p.point(x,y); verify(x==799 && y==300);
    {
        Motion outer(dx,dy);
        verify(Motion::current()->x==dx && Motion::current()->y==0);
        {
            Motion inner(-12,5);
            verify(Motion::current()->x==-12 && Motion::current()->y==5);
        }
        verify(Motion::current()==&outer);
    }
    verify(!Motion::current());
    p.warp(20,-1,800,600); p.point(x,y); verify(x==20 && y==0);
    p.axis(RX,0,emit); p.axis(RY,32000,emit);
    p.tick(4000,800,600,dx,dy); verify(dy>0 && dy<40);
    p.reset(emit);
    verify(!p.tick(5000,800,600,dx,dy));
    std::cout<<"KOTOR controller transitions, drag, focus, warp and cursor bounds passed\n";
}
