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

static void checkResumeMovement() {
    Pad p;
    std::vector<std::pair<Action, bool>> events;
    auto emit=[&](Action key, bool down) { events.emplace_back(key,down); };
    auto expect=[&](Action key, bool down) {
        verify(!events.empty() && events.front()==std::make_pair(key,down));
        events.erase(events.begin());
    };
    int reads=0;
    auto read=[&](int id,int& x,int& y) {
        verify(id==7); ++reads; x=18000; y=-32000; return true;
    };
    p.controllerAxis(7, LY, 32000, emit);
    p.controllerButton(7, A, true, emit);
    p.controllerButton(7, LS, true, emit);
    p.controllerButton(7, Menu, true, emit);
    expect(KeyS,true); expect(Primary,true); expect(F5,true);
    p.background=true;
    p.focus(false,emit); p.focus(false,emit); p.focus(true,emit);
    expect(Primary,false); expect(F5,false); expect(KeyS,false);
    p.resumeMovement(read,emit);
    verify(reads==0 && events.empty() && p.owner==-1);
    p.background=false;
    p.focus(true,emit); p.resumeMovement(read,emit); p.resumeMovement(read,emit);
    expect(KeyD,true); expect(KeyW,true);
    verify(reads==1 && events.empty() && p.owner==7 && !p.shifted && p.buttons.load()==0);
    p.deviceChanged(7,emit,true); p.resumeMovement(read,emit);
    expect(KeyW,false); expect(KeyD,false); expect(KeyD,true); expect(KeyW,true);
    p.focus(false,emit); p.deviceChanged(7,emit);
    p.focus(true,emit); p.resumeMovement(read,emit);
    expect(KeyW,false); expect(KeyD,false);
    verify(reads==2 && events.empty() && p.owner==-1);
    p.controllerAxis(7, LY, -32000, emit); p.focus(false,emit); p.focus(true,emit);
    p.resumeMovement([](int, int& x, int& y){x=0; y=0; return true;},emit);
    expect(KeyW,true); expect(KeyW,false);
    verify(events.empty() && p.owner==-1);
    p.controllerAxis(7, LY, -32000, emit); p.focus(false,emit); p.focus(true,emit);
    p.resumeMovement([](int,int&,int&){return false;},emit); p.resumeMovement(read,emit);
    expect(KeyW,true); expect(KeyW,false);
    verify(events.empty() && p.owner==-1 && reads==2);
}

static void checkTurretTransitions() {
    Pad p;
    std::vector<std::pair<Action, bool>> events;
    auto emit=[&](Action key, bool down) { events.emplace_back(key,down); };
    auto expect=[&](Action key, bool down) {
        verify(!events.empty() && events.front()==std::make_pair(key,down));
        events.erase(events.begin());
    };
    auto stopped=[&]() {
        int dx=1,dy=1;
        verify(!p.lx && !p.ly && !p.rx && !p.ry && !p.fx && !p.fy && !p.last);
        verify(!p.tick(10,1024,768,dx,dy) && !p.tick(40,1024,768,dx,dy));
        verify(dx==0 && dy==0);
    };
    auto moving=[&](int device) {
        p.controllerAxis(device,LX,30000,emit);
        p.controllerAxis(device,RY,-24000,emit);
        p.turretMode(true,emit); // Repeated module queries must not interrupt aiming.
        int dx,dy;
        p.tick(50,1024,768,dx,dy);
        verify(p.tick(80,1024,768,dx,dy) && dx>0 && dy<0);
    };

    // A diagonal held across the module transition releases exactly once.
    // The shared keyboard direction switches to aiming, while fire stays held.
    p.controllerAxis(7,LY,-32768,emit);
    p.controllerAxis(7,LX,32767,emit);
    p.controllerAxis(7,RTrigger,32767,emit);
    p.controllerAxis(7,RY,30000,emit);
    expect(KeyW,true); expect(KeyD,true); expect(Primary,true);
    verify(!p.keyboard(KeyW,true,false));
    p.turretMode(true,emit);
    p.turretMode(true,emit);
    expect(KeyD,false); expect(KeyW,false);
    verify(events.empty() && p.owner==7 && p.buttons.load()==1);
    verify(p.aimKeys[KeyW] && !p.keyboard(KeyW,false,false));
    stopped();
    p.controllerAxis(7,RTrigger,0,emit);
    expect(Primary,false);
    for (int axis : {LX,LY}) {
        for (int value : {-32768,32767,-21000,0}) p.controllerAxis(7,axis,value,emit);
    }
    verify(events.empty());
    for (Action a : {KeyA,KeyD,KeyW,KeyS}) {
        verify(!p.keyboard(a,true,false));
        verify(!p.keyboard(a,true,true));
        verify(!p.keyboard(a,false,false));
    }
    p.controllerButton(7,Menu,true,emit);
    p.controllerButton(7,Menu,false,emit);
    expect(Space,true); expect(Space,false);

    moving(7);
    p.deviceChanged(6,emit);
    verify(p.lx && p.ry); // Unrelated controller removal.
    p.deviceChanged(7,emit);
    verify(p.owner==-1 && p.turret);
    stopped();
    p.controllerAxis(5,LX,5800,emit);
    verify(p.owner==-1);
    p.controllerAxis(5,LY,-6500,emit); // Same takeover threshold as the right stick.
    verify(p.owner==5 && p.ly==-6500);
    moving(5);
    p.controllerButton(6,B,true,emit);
    verify(p.owner==6);
    stopped();
    p.controllerAxis(5,LX,30000,emit);
    verify(!p.lx);
    p.controllerButton(6,B,false,emit);
    expect(Escape,true); expect(Escape,false);
    moving(6);
    p.focus(false,emit);
    p.controllerAxis(6,LY,32767,emit);
    verify(!p.enabled && p.owner==-1 && p.turret);
    stopped();
    p.focus(true,emit);
    moving(6);
    p.turretMode(false,emit);
    verify(!p.turret && p.owner==6 && events.empty());
    stopped();
    p.controllerAxis(6,LX,-30000,emit);
    p.controllerAxis(6,LY,30000,emit);
    p.turretMode(false,emit);
    expect(KeyA,true); expect(KeyS,true);
    verify(events.empty());
    p.turretMode(true,emit);
    expect(KeyS,false); expect(KeyA,false);
    verify(events.empty());
}

static void checkTurretKeyboard() {
    Pad p;
    auto unexpected=[](Action, bool) { verify(false); };
    int x,y;
    std::uint32_t now=1;
    auto tick=[&]() { now+=20; return p.tick(now,1024,768,x,y); };
    auto aim=[&](Action key,bool down,bool repeat=false) {
        verify(!p.keyboard(key,down,repeat));
    };
    // Actual keyboard-only turn held through entry, without an attached pad.
    verify(p.keyboard(KeyD,true,false));
    int releases=0;
    p.turretMode(true,[&](Action key,bool down) {
        verify(key==KeyD && !down); ++releases;
    });
    verify(releases==1 && p.owner==-1);
    p.turretMode(true,unexpected);
    verify(!tick() && tick() && x>0 && !y);
    aim(KeyD,true,true);
    aim(KeyA,true);
    verify(!tick() && !x && !y);
    aim(KeyD,false);
    verify(tick() && x<0 && !y);
    aim(KeyW,true);
    verify(tick() && x<0 && y<0);
    aim(KeyS,true);
    verify(tick() && x<0 && !y);
    aim(KeyA,false);
    aim(KeyW,false);
    verify(tick() && !x && y>0);
    p.controllerAxis(4,LY,-32767,unexpected);
    verify(!tick());
    p.deviceChanged(4,unexpected);
    verify(!tick() && tick() && !x && y>0);
    aim(KeyS,false);
    verify(!tick());
    // Ordinary keyboard and fire events pass through. Focus loss releases only
    // keys that were actually sent and rejects stale repeats on refocus.
    verify(p.keyboard(Space,true,false) && p.keyboard(Space,false,false));
    verify(p.keyboard(KeyI,true,false));
    aim(KeyA,true);
    p.focus(false,[&](Action key,bool down) {
        verify(key==KeyI && !down); ++releases;
    });
    verify(releases==2 && p.aimKeys.none());
    p.focus(true,unexpected);
    aim(KeyA,true,true);
    verify(!tick() && !tick());
    aim(KeyW,true);
    verify(tick() && y<0);
    p.turretMode(false,unexpected);
    verify(!tick() && !tick() && p.aimKeys.none());
    verify(!p.keyboard(KeyW,true,true) && !p.keyboard(KeyW,false,false));
    for (Action a : {KeyA,KeyD,KeyW,KeyS}) {
        verify(p.keyboard(a,true,false));
        verify(p.keyboard(a,true,true));
        verify(p.keyboard(a,false,false));
    }
}

static void checkTurretMotion() {
    auto unexpected=[](Action, bool) { verify(false); };
    // Compare the actual per-tick raw deltas against the normal pointer, even
    // after reaching an edge, through precision mode and a timer wrap.
    Pad left,right,normal;
    left.turretMode(true,unexpected);
    right.turretMode(true,unexpected);
    std::uint32_t now=0xfffffff0u;
    std::mt19937 rng(405);
    for (int i=0;i<2000;++i) {
        const int x=int(rng()%65536)-32768, y=int(rng()%65536)-32768;
        now+=1+rng()%90;
        for (Pad* p : {&left,&right,&normal}) {
            p->change(LS,(i%5)==0,unexpected);
            p->axis(p==&left ? LX : RX,x,unexpected);
            p->axis(p==&left ? LY : RY,y,unexpected);
        }
        int nx,ny;
        const bool moved=normal.tick(now,1024,768,nx,ny);
        for (Pad* p : {&left,&right}) {
            int dx,dy;
            verify(p->tick(now,1024,768,dx,dy)==moved);
            verify(dx==nx && dy==ny && p->position.load()==normal.position.load());
        }
    }
    Pad p;
    p.turretMode(true,unexpected);
    int x,y;
    p.warp(1023,767,1024,768);
    verify(!p.tick(1,1024,768,x,y));
    p.axis(LX,32767,unexpected);
    p.axis(RX,32767,unexpected);
    verify(p.tick(36,1024,768,x,y) && x>=47 && x<=49 && !y);
    p.axis(RX,0,unexpected);
    verify(p.tick(71,1024,768,x,y) && x>0 && !y);
    p.axis(RX,-32767,unexpected);
    verify(!p.tick(106,1024,768,x,y) && !x && !y);
    p.axis(LX,0,unexpected);
    verify(p.tick(141,1024,768,x,y) && x<0 && !y);
    p.axis(LY,32767,unexpected);
    verify(p.tick(176,1024,768,x,y) && x<0 && y>0 && x*x+y*y<=50*50);
    p.axis(RX,0,unexpected);
    p.axis(RY,5000,unexpected);
    verify(p.tick(211,1024,768,x,y) && !x && y>0);
    p.axis(LY,0,unexpected);
    verify(!p.tick(246,1024,768,x,y) && !x && !y);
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
        else if (action<95) p.deviceChanged(device, emit);
        else if (action<98) p.turretMode((rng()&1)!=0, emit);
        else p.focus((rng()&1)!=0, emit);
        verify(!(active[KeyW] && active[KeyS]) && !(active[KeyA] && active[KeyD]));
        if (p.turret) verify(!active[KeyW] && !active[KeyS] && !active[KeyA] && !active[KeyD]);
        else verify(!p.lx && !p.ly);
        verify(p.buttons.load()==unsigned(active[Primary])+2u*unsigned(active[Secondary]));
        if (!p.enabled) verify(p.owner==-1 && !p.shifted && !p.rx && !p.ry && !p.lx && !p.ly);
    }
    p.reset(emit);
    for (bool down : active) verify(!down);
}

int main() {
    checkDevices();
    checkResumeMovement();
    checkTurretTransitions();
    checkTurretKeyboard();
    checkTurretMotion();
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
    std::cout<<"KOTOR controller transitions, turret aiming, drag, focus, warp and cursor bounds passed\n";
}
