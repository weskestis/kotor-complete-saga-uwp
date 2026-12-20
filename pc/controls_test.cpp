// SPDX-License-Identifier: GPL-2.0-or-later
#include "controls.hpp"
#include <cstdlib>
#include <iostream>
#include <random>
#include <utility>
#include <vector>

using namespace k1pad;
#define verify(ok) do { if (!(ok)) { std::cerr << "Failure at " << __LINE__ << ": " #ok "\n"; std::abort(); } } while (false)

static void checkDevices() {
    Pad p;
    std::vector<std::pair<Action, bool>> events;
    auto emit=[&](Action key, bool down) { events.emplace_back(key, down); };
    auto pair=[&](Action key) {
        verify(events.size()==2 && events[0]==std::make_pair(key,true)
                                && events[1]==std::make_pair(key,false));
        events.clear();
    };
    const Action bindings[][Right+1] = {
        {Primary, Escape, KeyR, Tab, Escape, Empty, Space, Empty, KeyG, KeyQ, KeyE, Two, Five, One, Three},
        {Enter, Backspace, KeyF, KeyV, F4, Empty, F5, Empty, ToggleGraphics, WheelUp, WheelDown,
         KeyI, KeyU, KeyL, KeyM}
    };
    for (int layer=0; layer<2; ++layer) {
        for (int button=A; button<=Right; ++button) {
            if (layer) p.controllerButton(0, LS, true, emit);
            p.controllerButton(0, button, true, emit);
            p.controllerButton(0, button, true, emit);
            p.controllerButton(0, LS, false, emit);
            p.controllerButton(0, button, false, emit);
            p.controllerButton(0, button, false, emit);
            if (bindings[layer][button]!=Empty) pair(bindings[layer][button]);
            else verify(events.empty());
            p.reset(emit);
        }
    }
    // A stray guide press, extended button, or resting auxiliary pad must
    // never lock out the controller that starts the game.
    p.controllerButton(1, Guide, true, emit);
    p.controllerButton(1, Right+1, true, emit);
    p.controllerButton(1, A, false, emit);
    p.controllerAxis(1, LX, -11999, emit);
    p.controllerAxis(1, LY, 8000, emit);
    p.controllerAxis(1, RX, -5800, emit);
    p.controllerAxis(1, LTrigger, -32768, emit);
    p.controllerAxis(1, RTrigger, 10000, emit);
    p.controllerAxis(1, RTrigger+1, 32767, emit);
    verify(p.owner==-1 && events.empty());
    p.controllerAxis(2, RX, 6500, emit);
    verify(p.owner==2 && p.rx==6500);
    p.controllerAxis(2, RX, 0, emit);
    p.controllerButton(2, A, true, emit);
    p.controllerButton(1, A, false, emit);
    p.controllerButton(1, X, true, emit);
    p.controllerAxis(1, LX, -32000, emit);
    p.deviceChanged(1, emit);
    verify(events.size()==1 && p.owner==2 && p.buttons.load()==1);
    p.controllerButton(2, A, false, emit);
    pair(Primary);
    p.controllerButton(1, LS, true, emit);
    p.controllerButton(2, View, true, emit);
    p.controllerButton(1, Menu, true, emit);
    verify(p.owner==1 && p.shifted);
    p.deviceChanged(1, emit);
    pair(F5);
    verify(p.owner==-1 && !p.shifted);
    p.controllerAxis(2, LTrigger, 16000, emit);
    p.controllerAxis(2, LTrigger, 8100, emit);
    p.controllerAxis(2, RX, 31000, emit);
    p.background=true;
    p.focus(false, emit);
    p.focus(true, emit); // Window shown while app is suspended.
    p.controllerButton(1, A, true, emit);
    p.controllerAxis(2, LY, -32000, emit);
    verify(!p.enabled && p.owner==-1 && p.rx==0 && p.buttons.load()==0);
    pair(Secondary);
    p.background=false;
    p.focus(true, emit);
    p.controllerButton(2, B, true, emit);
    p.controllerButton(2, View, true, emit);
    p.controllerButton(2, B, false, emit);
    p.focus(false, emit);
    pair(Escape);
    // Mix a physical keyboard with equivalent controller keys, including
    // the reverse release order and a device removal while the key is down.
    auto key=[&](Action a, bool down, bool repeat=false) {
        if (p.keyboard(a, down, repeat)) emit(a, down);
    };
    key(F4,true);
    p.focus(true, emit);
    key(KeyW,true);
    p.controllerAxis(2, LY, -18000, emit);
    key(KeyW,false);
    verify(events.size()==1);
    p.controllerAxis(2, LY, 0, emit);
    pair(KeyW);
    p.controllerButton(2, B, true, emit);
    key(Escape,true);
    p.deviceChanged(2, emit);
    verify(events.size()==1);
    p.focus(false, emit);
    pair(Escape);
    p.focus(true, emit);
    key(Escape,true,true);
    key(Escape,false);
    verify(events.empty());
    key(KeyM,true);
    key(KeyM,false);
    pair(KeyM);
}

static void checkRandomTransitions() {
    Pad p;
    bool active[ToggleGraphics+1]{};
    auto emit=[&](Action key, bool down) {
        verify(key>Empty && key<=ToggleGraphics && active[key]!=down);
        active[key]=down;
    };
    std::mt19937 rng(0x4b315041);
    for (int i=0; i<100000; ++i) {
        const int device=int(rng()%3);
        const int action=int(rng()%100);
        if (action<45) p.controllerButton(device, int(rng()%18), (rng()&1)!=0, emit);
        else if (action<92) p.controllerAxis(device, int(rng()%7), int(rng()%65536)-32768, emit);
        else if (action<97) p.deviceChanged(device, emit);
        else p.focus((rng()&1)!=0, emit);
        verify(!(active[KeyW] && active[KeyS]) && !(active[KeyA] && active[KeyD]));
        verify(p.buttons.load()==unsigned(active[Primary])+2u*unsigned(active[Secondary]));
        if (!p.enabled) verify(p.owner==-1 && !p.shifted && !p.rx && !p.ry);
    }
    p.reset(emit);
    for (bool down : active) verify(!down);
}

int main() {
    checkDevices();
    checkRandomTransitions();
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
