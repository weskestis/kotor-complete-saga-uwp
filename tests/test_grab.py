#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the installed XServer grab methods in a deterministic lock-order test."""
from pathlib import Path
import os, subprocess, sys, tempfile

head=r"""
#include <array>
#include <atomic>
#include <cassert>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>
using U32=unsigned int;using S32=int;
enum {Success=0,GrabSuccess=0,BadWindow=3,None=0,NotifyNormal=0,NotifyGrab=1,NotifyUngrab=2,ButtonPressMask=1,ButtonReleaseMask=2,PointerMotionMask=4};
thread_local int registry=0,grab=0;
std::atomic<bool> reverseOrder=false,dispatchOrder=false,blockedCursor=false;
std::atomic<bool> trigger=false,deleting=false,dispatching=false;
struct Tracked {
 bool windowLock;
 explicit Tracked(bool w=false):windowLock(w){}
 std::recursive_mutex mutex;
 void lock(){
  if(windowLock && !registry && grab)dispatchOrder=true;
  if(!windowLock && !grab && registry)reverseOrder=true;
  mutex.lock();++(windowLock?registry:grab);
 }
 void unlock(){--(windowLock?registry:grab);mutex.unlock();}
};
#define BOXEDWINE_MUTEX Tracked
#define BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(m) const std::lock_guard lock(m)
struct Display {U32 displayId;};
using DisplayDataPtr=std::shared_ptr<Display>;
struct Window;
using XWindowPtr=std::shared_ptr<Window>;
struct Window:std::enable_shared_from_this<Window> {
 U32 id,moves=0,clicks=0; XWindowPtr parent;
 explicit Window(U32 id):id(id){}
 void onDestroy(){}
 void buttonNotify(const DisplayDataPtr&,U32,S32,S32,bool){clicks++;}
 void motionNotify(const DisplayDataPtr&,S32,S32){moves++;}
 bool mouseMoveScreenCoords(S32,S32){moves++;return true;}
 bool mouseButtonScreenCoords(U32,S32,S32,bool){clicks++;return true;}
 XWindowPtr getWindowFromPoint(S32,S32){return shared_from_this();}
 int getCursor(){return 1;}
};
struct KThread{};
struct KSystem{static U32 getMilliesSinceStart(){return 1;}};
struct KNativeSystem{
 static KNativeSystem* getCurrentInput(){static KNativeSystem input;return &input;}
 static KNativeSystem* getScreen(){return getCurrentInput();}
 void getMousePos(S32* x,S32* y){*x=597;*y=408;}
 void setCursor(int){if(registry || grab)blockedCursor=true;}
};
struct XServer {
 struct Windows{
  std::array<XWindowPtr,20> entries{};
  XWindowPtr get(U32 id){return entries.at(id);}
  void remove(U32 id){
   entries.at(id).reset();
   if(trigger){deleting=true;while(!dispatching)std::this_thread::yield();}
  }
 } windows;
 BOXEDWINE_MUTEX windowsMutex{true};
 XWindowPtr root=std::make_shared<Window>(1), pointerWindow=root;
 XWindowPtr getWindow(U32 id){
  if(trigger && grab)dispatching=true;
  BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(windowsMutex);return windows.get(id);
 }
 DisplayDataPtr getDisplayDataById(U32 id){return std::make_shared<Display>(Display{id});}
 void pointerMoved(XWindowPtr,XWindowPtr,S32,S32,U32){}
 U32 keyboardFocus(){return 0;}
 void setInputFocus(DisplayDataPtr,U32,U32,U32){}
 void mouseMove(S32,S32,bool);
 void mouseButton(U32,S32,S32,bool);
 int destroyWindow(U32);
 int closeDisplay(KThread*,const DisplayDataPtr&);
"""
tail=r"""
int main(){
 XServer s;
 auto d1=s.getDisplayDataById(2), d2=s.getDisplayDataById(3);
 auto first=s.windows.entries[10]=std::make_shared<Window>(10);
 auto second=s.windows.entries[11]=std::make_shared<Window>(11);
 auto third=s.windows.entries[12]=std::make_shared<Window>(12);
 auto fourth=s.windows.entries[13]=std::make_shared<Window>(13);
 s.grabPointer(d1,first,first,PointerMotionMask,0);
 s.mouseButton(1,12,24,true);s.mouseMove(12,24,false);
 bool delivery=first->clicks==0&&first->moves==1;
 s.grabPointer(d2,second,{},ButtonPressMask|ButtonReleaseMask,0);
 s.closeDisplay(nullptr,d1);
 s.destroyWindow(10);
 s.mouseButton(1,597,408,true);s.mouseButton(1,597,408,false);
 bool survive=s.grabbedId==11&&second->clicks==2&&s.grabbedConfinedId==0;
 s.closeDisplay(nullptr,d2);
 bool close=!s.isGrabbed;
 s.grabPointer(d2,third,{},PointerMotionMask,0);
 s.destroyWindow(12);
 bool released=!s.isGrabbed;
 std::cout<<"delivery="<<delivery<<" preserveNew="<<survive<<" close="<<close<<" destroy="<<released
          <<" orderCycle="<<(dispatchOrder&&reverseOrder)<<" lockedSDL="<<blockedCursor<<std::endl;
 if((dispatchOrder&&reverseOrder)||blockedCursor||!delivery||!survive||!close||!released)return 1;
 s.grabPointer(d2,fourth,{},ButtonPressMask,0);
 trigger=true;
 std::thread teardown([&]{s.destroyWindow(13);});
 while(!deleting)std::this_thread::yield();
 std::thread click([&]{s.mouseButton(1,597,408,true);});
 teardown.join();click.join();
 assert(!s.isGrabbed && !s.root->clicks && !fourth->clicks);
 std::cout<<"Concurrent window teardown and button delivery completed without a stray click\n";
}
"""
def generate(root,patch=None):
    h=(root/'source/x11/xserver.h').read_text()
    s=(root/'source/x11/xserver.cpp').read_text()
    if patch:
        h,s=patch(h,s)
    def method(sig):
        i=s.index(sig)
        return s[i:s.index('\n}',i)+2]+'\n'
    fields=h[h.index('U32 grabbedId'):h.index('U32 extensionXinput2;')]
    decls=h[h.index('U32 grabPointer('):h.index('U32 setInputFocus(')]
    close=method('int XServer::closeDisplay(').split('BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(displayMutex);')[0]
    return (head+fields+decls+'\n};\n'+method('U32 XServer::grabPointer(')+method('U32 XServer::ungrabPointer(')
        +method('int XServer::destroyWindow(')+method('void XServer::mouseMove(')+method('void XServer::mouseButton(')
        +close+'return Success;\n}\n'+tail)

if __name__=='__main__':
    from test_k1_focus import generate as prepare
    with tempfile.TemporaryDirectory(prefix='grab-') as folder:
        prepare(Path(sys.argv[1]).resolve(), Path(folder))
        cpp=Path(folder)/'grab.cpp'
        cpp.write_text(generate(Path(folder)))
        binary=cpp.with_suffix('')
        subprocess.run([os.getenv('CXX','g++'),'-std=c++17','-O1','-pthread',str(cpp),'-o',str(binary)],check=True)
        raise SystemExit(subprocess.run([str(binary)],timeout=10).returncode)
