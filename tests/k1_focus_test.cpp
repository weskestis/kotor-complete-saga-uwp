// SPDX-License-Identifier: GPL-2.0-or-later
#include "../pc/controls.hpp"
#include "../pc/k1_startup.hpp"
#include <cassert>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Boxedwine uses multi-token macros and X keycodes, not SDL scancodes.
#define U32 unsigned int
#define U64 unsigned long long int
#define S32 int
#define BOXEDWINE_MULTI_THREADED
#define BOXEDWINE_MUTEX std::recursive_mutex
#define BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(m) const std::lock_guard lock(m)
enum : unsigned { None=0, PointerRoot=1, Success=0, BadWindow=3, XK_w='w', XK_a='a', XK_d='d', XK_s='s' };
struct XKeyboard {
    static U32 keycodeToKeysym(U32 code, U32) {
        switch(code) {
        case 25: return XK_w;
        case 38: return XK_a;
        case 39: return XK_s;
        case 40: return XK_d;
        default: return 0;
        }
    }
};
struct KNativeSystem {
    static KNativeSystem* getCurrentInput() { static KNativeSystem input; return &input; }
    void getMousePos(S32* x, S32* y) { *x=78; *y=204; }
};
struct BString : std::string { void append(U32, int) {} };
void klog(const char*) {}
struct DisplayData { U32 displayId=1; };
using DisplayDataPtr=std::shared_ptr<DisplayData>;
struct KMemory { U32 result[3]{}; void writed(U32 a,U32 v){ result[a]=v; } };
struct CPU { KMemory* memory; U32 eax; };
#define EAX cpu->eax
#define ARG1 0
#define ARG2 1
#define ARG3 2

struct Window {
    U32 id;
    bool mapped(){return true;}
    U32 width(){return 640;}
    U32 height(){return 480;}
    bool focused=false;
    bool walking=false;
    std::vector<int> events{};
    void focusIn(){ assert(!focused); focused=true; events.push_back(100); }
    void focusOut(){ assert(focused && !walking); focused=false; events.push_back(-100); }
    void keyScreenCoords(U32 k, S32 x, S32 y, bool down) {
        assert(focused && x==78 && y==204);
        if(k==25) { assert(walking!=down); walking=down; }
        events.push_back(down ? int(k) : -int(k));
    }
    void onDestroy() { assert(!focused); }
};
using XWindowPtr=std::shared_ptr<Window>;
struct XServer {
    static XServer* getServer(){ static XServer s; return &s; }
    struct Windows {
        XWindowPtr items[2]{std::make_shared<Window>(Window{10}), std::make_shared<Window>(Window{11})};
        XWindowPtr get(U32 id){return id==10||id==11 ? items[id-10] : nullptr;}
        void remove(U32 id){items[id-10].reset();}
    } windows;
    BOXEDWINE_MUTEX windowsMutex;
    bool trace=false;
    U32 grabbedId=0;
    XWindowPtr root;
    void ungrabPointer(int,int=0,int=0) {}
    XWindowPtr getWindow(U32 id){BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(windowsMutex);return windows.get(id);}
    DisplayDataPtr getDisplayDataByAddressOfDisplay(KMemory*,int){ return std::make_shared<DisplayData>(); }
    U32 setInputFocus(const DisplayDataPtr&, U32, U32, U32, bool=false);
    int destroyWindow(U32);
    void key(U32,bool);
#include "focus_fields.inc"
};
#include "focus_dispatch.inc"
int main() {
    auto* s=XServer::getServer();
    auto a=s->getWindow(10), b=s->getWindow(11);
    auto focus=[&](U32 id){ assert(s->setInputFocus({},id,2,0)==Success); };
    auto check=[&](U32 id,U32 revert) {
        KMemory mem;
        CPU c{&mem,1};
        x11_GetInputFocus(&c);
        assert(c.eax==Success && mem.result[1]==id && mem.result[2]==revert);
    };
    k1pad::Pad pad;
    auto send=[&](k1pad::Action action,bool down) {
        U32 code=0;
        switch(action) {
        case k1pad::KeyW:code=25;break;
        case k1pad::KeyA:code=38;break;
        case k1pad::KeyS:code=39;break;
        case k1pad::KeyD:code=40;break;
        case k1pad::Tab:code=23;break;
        case k1pad::Space:code=65;break;
        case k1pad::F5:code=71;break;
        default:assert(false);
        }
        s->key(code,down);
    };
    auto axis=[&](int n,int v){pad.controllerAxis(0,n,v,send);};
    auto tap=[&](int n){ pad.controllerButton(0,n,true,send);pad.controllerButton(0,n,false,send); };
    check(None,0);
    axis(k1pad::LY,-25000);
    tap(k1pad::Menu); tap(k1pad::Y);
    pad.controllerButton(0,k1pad::LS,true,send); tap(k1pad::Menu); pad.controllerButton(0,k1pad::LS,false,send);
    focus(10);check(10,2);
    focus(10);axis(k1pad::LY,-28000);
    assert((a->events==std::vector<int>{100,25}));
    focus(11);axis(k1pad::LY,0);
    assert((a->events==std::vector<int>{100,25,-25,-100}));
    assert((b->events==std::vector<int>{100,25,-25}));
    axis(k1pad::LX,-30000);axis(k1pad::LY,30000);
    focus(PointerRoot);check(PointerRoot,2);
    axis(k1pad::LY,0);axis(k1pad::LX,29000);
    focus(10);pad.focus(false,send);
    assert((a->events==std::vector<int>{100,25,-25,-100,100,40,-40}));
    assert((b->events==std::vector<int>{100,25,-25,38,39,-38,-39,-100}));
    focus(None); check(None,2);
    pad.focus(true,send);axis(k1pad::LY,-30000);
    pad.deviceChanged(0,send);
    focus(10);check(10,2);
    assert(!a->walking);
    std::thread keys([&]{for(int i=0;i<25000;++i){axis(k1pad::LY,-29000);axis(k1pad::LY,0);}});
    std::thread windows([&]{for(int i=0;i<10000;++i){focus(11);focus(None);focus(10);}});
    for(int i=0;i<50000;++i){
        const U64 snap=s->keyboardFocus();
        const U32 id=static_cast<U32>(snap);
        assert((snap>>32)==2 && (id==10||id==11||id==None));
    }
    keys.join();windows.join();
    assert(!a->walking && !b->walking);
    axis(k1pad::LY,-29000);
    std::thread changing([&]{
        for (int i=0;i<1500;++i) {
            auto rc=s->setInputFocus({},10,2,0);
            assert(rc==Success || rc==BadWindow);
        }
    });
    assert(s->destroyWindow(10)==Success);
    changing.join();
    check(None,0);
    axis(k1pad::LY,0);
    assert(!a->walking && !a->focused);
    std::cout<<"Guest focus gaps, movement handoff, one-shot actions, concurrent changes and window teardown passed\n";
}
