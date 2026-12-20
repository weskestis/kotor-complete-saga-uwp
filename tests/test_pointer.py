#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Let another window take the pointer during an in-flight crossing event."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

head=r"""
#include <atomic>
#include <cassert>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
using U32=unsigned; using S32=int; using U64=unsigned long long;
enum {Success=0,GrabSuccess=0,None=0,PointerRoot=1,NotifyNormal=0,NotifyGrab=1,NotifyUngrab=2,PointerMotionMask=4};
#define BOXEDWINE_MUTEX std::recursive_mutex
#define BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(m) const std::lock_guard lock(m)
struct Display {U32 displayId;};
using DisplayDataPtr=std::shared_ptr<Display>;
struct Window;
using XWindowPtr=std::shared_ptr<Window>;
thread_local XWindowPtr hovered;
struct Window {
 U32 id; XWindowPtr parent;
 explicit Window(U32 n):id(n){}
 int mapWindow(){return Success;}
 int unmapWindow(){return Success;}
 bool mapped(){return true;}
 bool isThisAndAncestorsMapped(){return true;}
 XWindowPtr getParent(){return parent;}
 void motionNotify(const DisplayDataPtr&,S32,S32){}
 bool mouseMoveScreenCoords(S32,S32){return true;}
 XWindowPtr getWindowFromPoint(S32,S32){return hovered;}
 int getCursor(){return id;}
};
struct KSystem {static U32 getMilliesSinceStart(){return 1;}};
struct KNativeSystem{
 static KNativeSystem* getCurrentInput(){static KNativeSystem input;return &input;}
 static KNativeSystem* getScreen(){return getCurrentInput();}
 void getMousePos(S32* x,S32* y,bool=true){*x=597;*y=408;}
 std::atomic<int> cursor{0};
 void setCursor(int c){cursor=c;}
};
struct BString:std::string {void append(U32,int){}};
void klog(const char*){}
struct XServer{
 XServer* server=this;
 bool trace=false;
 BOXEDWINE_MUTEX windowsMutex,keyboardMutex;
 XWindowPtr root=std::make_shared<Window>(2), pointerWindow, inputFocus;
 XWindowPtr getWindow(U32 id){return std::make_shared<Window>(id);}
 DisplayDataPtr getDisplayDataById(U32 id){return std::make_shared<Display>(Display{id});}
 U64 keyboardFocus(){return 0;}
 void setInputFocus(DisplayDataPtr,U32,U32,U32){}
 std::atomic<bool> entered{false},resume{false},stable{true};
 void pointerMoved(const XWindowPtr& from,const XWindowPtr& to,S32,S32,U32) {
  assert(from && to);
  if(to->id==10){
   const U32 id=from->id;
   entered.store(true);
   while(!resume.load()) std::this_thread::yield();
   stable.store(id==from->id);
  }
 }
 int mapWindow(const DisplayDataPtr&,const XWindowPtr&);
 int unmapWindow(const DisplayDataPtr&,const XWindowPtr&);
 void updateCursor(const XWindowPtr&);
 void mouseMove(S32,S32,bool);
"""
tail=r"""
int main(){
 int count=0;
 auto d=std::make_shared<Display>(Display{8});
 auto a=std::make_shared<Window>(10), b=std::make_shared<Window>(11);
 for(int op=0;op<3;op++) {
  XServer s;s.initialize(); KNativeSystem::getScreen()->cursor=0;
  std::thread prior([&]{
   hovered=a;
   if(op==0)s.mouseMove(12,24,false);
   if(op==1)s.mapWindow(d,a);
   if(op==2)s.unmapWindow(d,a);
  });
  while(!s.entered.load()) std::this_thread::yield();
  hovered=b;
  if(op==0)s.mapWindow(d,b);
  else s.mouseMove(597,408,false);
  s.updateCursor(b);
  s.resume.store(true);
  prior.join();
  const bool latest=std::atomic_load(&s.pointerWindow)==b;
  const bool cursor=KNativeSystem::getScreen()->cursor==11;
  std::cout<<"op="<<op<<" stable="<<s.stable<<" latest="<<latest<<" cursor="<<cursor<<"\n";
  if(s.stable&&latest&&cursor)count++;
 }
 XServer s;s.initialize();s.resume.store(true);hovered=b;
 s.grabPointer(d,a,{},PointerMotionMask,0);
 assert(std::atomic_load(&s.pointerWindow)==a);
 s.ungrabPointer(0);
 assert(std::atomic_load(&s.pointerWindow)==b);
 return count==3 ? 0 : 1;
}
"""

def generate(root):
    h=(root/'source/x11/xserver.h').read_text()
    s=(root/'source/x11/xserver.cpp').read_text()
    def method(sig):
        i=s.index(sig)
        return s[i:s.index('\n}',i)+2]+'\n'
    fields=h[h.index('U32 grabbedId'):h.index('U32 extensionXinput2;')]
    decls=h[h.index('U32 grabPointer('):h.index('U32 setInputFocus(')]
    initial=next(l for l in method('const XWindowPtr& XServer::getRoot()').splitlines() if 'pointerWindow' in l)
    return (head+fields+decls+'\nvoid initialize(){'+initial+'}\n};\n'+method('U32 XServer::grabPointer(')+method('U32 XServer::ungrabPointer(')
        +method('int XServer::mapWindow(')+method('int XServer::unmapWindow(')+method('void XServer::mouseMove(')
        +method('void XServer::updateCursor(')+tail)

def check(root):
    with tempfile.TemporaryDirectory(prefix='pointer-') as folder:
        cpp=Path(folder)/'pointer.cpp'
        cpp.write_text(generate(root))
        binary=cpp.with_suffix('')
        subprocess.run([os.getenv('CXX','g++'),'-std=c++17','-O1','-pthread',str(cpp),'-o',str(binary)],check=True)
        return subprocess.run([str(binary)],timeout=10).returncode

if __name__=='__main__':
    from test_k1_focus import generate as prepare
    with tempfile.TemporaryDirectory(prefix="pointer-src-") as folder:
        prepare(Path(sys.argv[1]).resolve(), Path(folder))
        raise SystemExit(check(Path(folder)))
