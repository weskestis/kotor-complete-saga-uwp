// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <bitset>
#include <cmath>
#include <cstdint>

namespace k1pad {
// SDL2's game controller indices and physical USB keyboard scancodes.
// Keep this independent of SDL so the input transitions can be tested offline.
enum Button { A, B, X, Y, View, Guide, Menu, LS, RS, LB, RB, Up, Down, Left, Right,
              LT, RT, Forward, Backward, TurnLeft, TurnRight, Count };
enum Axis { LX, LY, RX, RY, LTrigger, RTrigger };
enum Action {
    Empty=0, KeyA=4, KeyD=7, KeyE=8, KeyF=9, KeyG=10, KeyI=12, KeyL=15, KeyM=16,
    KeyQ=20, KeyR=21, KeyS=22, KeyU=24, KeyV=25, KeyW=26, One=30, Two=31, Three=32,
    Five=34, Enter=40, Escape=41, Backspace=42, Tab=43, Space=44, F4=61, F5=62,
    Primary=256, Secondary, WheelUp, WheelDown, ToggleGraphics
};

// The X11 bridge delivers the same movement to both absolute motion handlers
// and XI2 raw input consumers. Preserve the unclamped delta during dispatch.
struct Motion {
    int x, y;
    const Motion* previous;
    static const Motion*& current() {
        static thread_local const Motion* active = nullptr;
        return active;
    }
    Motion(int dx, int dy) : x(dx), y(dy), previous(current()) { current()=this; }
    ~Motion() { current()=previous; }
    Motion(const Motion&)=delete;
    Motion& operator=(const Motion&)=delete;
};

struct Pad {
    // A guest thread can warp or query the cursor while the SDL owner dispatches input.
    std::atomic<unsigned> position{0};
    std::atomic<unsigned> buttons{0};
    Action held[Count]{};
    std::bitset<Primary> physicalKeys;
    std::bitset<Primary> aimKeys;
    int owner = -1;
    bool enabled = true, background = false, shifted = false, turret = false;
    int lx = 0, ly = 0, rx = 0, ry = 0;
    float fx = 0, fy = 0;
    std::uint32_t last = 0;
    int resumeOwner = -1;
    static constexpr int movePress = 12000, triggerPress = 13200;
    static constexpr float deadzone = 0.18f;

    static unsigned pack(int x, int y, int w, int h) {
        if (w < 1 || h < 1) return 0;
        return (unsigned(x<0 ? 0 : x<w ? x : w-1) << 16) |
               unsigned(y<0 ? 0 : y<h ? y : h-1);
    }
    void warp(int x, int y, int w, int h) { position.store(pack(x,y,w,h)); }
    void point(int& x, int& y) const {
        const unsigned p=position.load();
        x=int(p>>16); y=int(p&65535);
    }

    static Action mapping(int button, bool alternate) {
        static const Action regular[Count] = {
            Primary, Escape, KeyR, Tab, Escape, Empty, Space, Empty, KeyG, KeyQ, KeyE,
            Two, Five, One, Three, Secondary, Primary, KeyW, KeyS, KeyA, KeyD
        };
        static const Action layer[Count] = {
            Enter, Backspace, KeyF, KeyV, F4, Empty, F5, Empty, ToggleGraphics, WheelUp, WheelDown,
            KeyI, KeyU, KeyL, KeyM, Secondary, Primary, KeyW, KeyS, KeyA, KeyD
        };
        return alternate ? layer[button] : regular[button];
    }
    template<typename Emit> void change(int button, bool down, Emit emit) {
        if (button<0 || button>=Count) return;
        if (button==LS) { shifted=down; return; }
        if (turret && down && button>=Forward) return;
        if (down == (held[button]!=Empty)) return;
        // Keep the original binding until release, even if LS was released earlier.
        const Action a = down ? mapping(button,shifted) : held[button];
        if (a==Empty) return;
        held[button] = down ? a : Empty;
        for (int i=0;i<Count;++i) {
            if (i!=button && held[i]==a) return; // e.g. overlapping A + RT clicks
        }
        if (a<Primary && physicalKeys[a]) return;
        if (a==Primary || a==Secondary) {
            const unsigned mask=(a==Primary ? 1u : 2u);
            if (down) buttons.fetch_or(mask); else buttons.fetch_and(~mask);
        }
        emit(a,down);
    }
    void clearMotion(bool restartClock=true) {
        lx=ly=rx=ry=0;
        fx=fy=0;
        if (restartClock) last=0;
    }
    template<typename Emit> void turretMode(bool active, Emit emit) {
        if (active==turret) return;
        // KOTOR's keyboard turret rotation can diverge at low frame rates.
        // Finish walking input, then aim both sticks and WASD through mouse motion.
        if (active) {
            for (int i=Forward; i<Count; ++i) change(i,false,emit);
            // Shared keys are still down if the keyboard was also holding them.
            for (int i=Forward; i<Count; ++i) {
                const Action key=mapping(i,false);
                if (!physicalKeys[key]) continue;
                physicalKeys[key]=false;
                aimKeys[key]=true;
                emit(key,false);
            }
        } else {
            // An autorepeat or late release must not start movement in the next area.
            aimKeys.reset();
        }
        clearMotion();
        turret=active;
    }
    template<typename Emit> void axis(int axisId, int value, Emit emit) {
        switch (axisId) {
        case RX: rx=value; return;
        case RY: ry=value; return;
        case LTrigger: case RTrigger: {
            const int button=axisId==LTrigger ? LT : RT;
            change(button,value>(held[button]!=Empty ? 6800 : triggerPress),emit);
            return;
        }
        case LX: case LY: {
            if (turret) {
                (axisId==LX ? lx : ly)=value;
                return;
            }
            const int neg=axisId==LX ? TurnLeft : Forward;
            const int pos=axisId==LX ? TurnRight : Backward;
            const bool negative=value<-(held[neg]!=Empty ? 7500 : movePress);
            const bool positive=value> (held[pos]!=Empty ? 7500 : movePress);
            // A fast direction change can jump over neutral in one event.
            if (!negative) change(neg,false,emit);
            if (!positive) change(pos,false,emit);
            if (negative) change(neg,true,emit);
            if (positive) change(pos,true,emit);
            return;
        }
        }
    }
    // Return true only if the physical event should reach the guest. A
    // keyboard release must not end movement still held on the gamepad.
    bool keyboard(unsigned code, bool down, bool repeat) {
        if (!enabled) return false;
        if (!code || code>=Primary) return true;
        if (turret && (code==KeyW || code==KeyA || code==KeyS || code==KeyD)) {
            if (!repeat || !down) aimKeys[code]=down;
            return false;
        }
        if ((!down || repeat) && !physicalKeys[code]) return false;
        physicalKeys[code]=down;
        for (Action a : held) if (unsigned(a)==code) return false;
        return true;
    }
    template<typename Emit> void releaseController(Emit emit) {
        for (int i=0;i<Count;++i) change(i,false,emit);
        clearMotion();
        owner=-1;
    }
    template<typename Emit> void reset(Emit emit) {
        releaseController(emit);
        aimKeys.reset();
        for (unsigned i=1; i<Primary; ++i) {
            if (physicalKeys[i]) emit(static_cast<Action>(i), false);
        }
        physicalKeys.reset();
    }

    template<typename Emit> void focus(bool active, Emit emit) {
        enabled = active && !background;
        if (!enabled) {
            if (owner >= 0) resumeOwner = owner;
            reset(emit);
        }
    }
    template<typename Emit> void deviceChanged(int instance, Emit emit, bool remapped=false) {
        if (instance == owner) {
            if (remapped) resumeOwner = owner;
            releaseController(emit);
        }
        if (!remapped && instance == resumeOwner) resumeOwner = -1;
    }
    // The last physical tilt may be unchanged for many frames. SDL sends
    // no new motion event for that case. Restore only live walking input,
    // never cached directions or action buttons, and only for the owner.
    template<typename Read, typename Emit> void resumeMovement(Read read, Emit emit) {
        if (!enabled || resumeOwner < 0) return;
        const int id = resumeOwner;
        resumeOwner = -1;
        if (owner >= 0 || turret) return;
        int x=0, y=0;
        if (!read(id,x,y)) return;
        controllerAxis(id,LX,x,emit);
        controllerAxis(id,LY,y,emit);
    }
    template<typename Emit> void controllerButton(int instance, int button, bool down, Emit emit) {
        // SDL's extra buttons overlap our synthetic trigger and movement indices.
        if (!enabled || instance < 0 || button < A || button > Right || button == Guide) return;
        if (instance != owner) {
            // Allow a different gamepad to take over on a deliberate press when
            // the first one is idle, never halfway through a drag or a chord.
            if (!down || shifted) return;
            for (Action a : held) if (a != Empty) return;
            clearMotion(turret);
            owner=instance;
        }
        change(button, down, emit);
    }
    template<typename Emit> void controllerAxis(int instance, int axisId, int value, Emit emit) {
        if (!enabled || instance < 0) return;
        if (owner < 0) {
            // A trigger at rest, stick drift or an unrecognized axis must not
            // reserve the controller slot before any real input.
            switch (axisId) {
            case LX: case LY:
                if (!turret) {
                    if (value >= -movePress && value <= movePress) return;
                    break;
                }
                [[fallthrough]];
            case RX: case RY:
                if (std::fabs(float(value)) <= deadzone * 32768.f) return;
                break;
            case LTrigger: case RTrigger:
                if (value <= triggerPress) return;
                break;
            default: return;
            }
            owner=instance;
        }
        if (owner == instance) axis(axisId, value, emit);
    }

    // Travel in guest pixels. The small initial slope preserves precision on
    // menu icons. Full tilt crosses the screen in about three quarters of a second.
    bool tick(std::uint32_t now, int w, int h, int& dx, int& dy) {
        const std::uint32_t elapsed = last ? now-last : 0;
        last=now; dx=dy=0;
        if (w<1 || h<1 || !elapsed) return false;
        float vx=0, vy=0;
        const float sensitivity=shifted?0.32f:1.34f;
        const float ms=float(elapsed>35 ? 35 : elapsed);
        auto addStick=[&](int sx, int sy) {
            const float x=sx/32768.f, y=sy/32768.f;
            const float len=std::sqrt(x*x+y*y);
            if (len<=deadzone) return;
            const float a=((len>1.f ? 1.f : len)-deadzone)/(1.f-deadzone);
            const float travel=(0.1f+0.9f*a)*a*sensitivity*float(w)*ms/1000.f;
            vx+=x*travel/len;
            vy+=y*travel/len;
        };
        addStick(rx,ry);
        if (turret) {
            addStick(lx,ly);
            if (aimKeys.any()) {
                addStick((int(aimKeys[KeyD])-int(aimKeys[KeyA]))*32767,
                         (int(aimKeys[KeyS])-int(aimKeys[KeyW]))*32767);
            }
        }
        if (vx==0 && vy==0) { fx=fy=0; return false; }
        if (turret) {
            // Combining input sources must not increase the maximum aim speed.
            const float speed2=vx*vx+vy*vy;
            const float limit=sensitivity*float(w)*ms/1000.f;
            if (speed2>limit*limit) {
                const float scale=limit/std::sqrt(speed2);
                vx*=scale; vy*=scale;
            }
        }
        fx+=vx; fy+=vy;
        const int ix=int(fx), iy=int(fy);
        fx-=float(ix); fy-=float(iy);
        if (!(ix || iy)) return false;
        // Keep sending raw movement even after a menu pointer hits an edge.
        dx=ix; dy=iy;
        unsigned prev=position.load(), next;
        do {
            next=pack(int(prev>>16)+ix,int(prev&65535)+iy,w,h);
            if (prev==next) return true;
        } while (!position.compare_exchange_weak(prev,next));
        return true;
    }
};
}
