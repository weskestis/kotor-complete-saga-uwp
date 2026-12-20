#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the live X11 focus and unmap methods against an isolated window tree."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

head=r"""
#include <array>
#include "k1_startup.hpp"
#include <cassert>
#include <atomic>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#define U32 unsigned int
#define U64 unsigned long long int
#define S32 int
#define BOXEDWINE_MULTI_THREADED
#define BOXEDWINE_MUTEX std::recursive_mutex
#define BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(m) const std::lock_guard lock(m)
enum : unsigned {None=0,PointerRoot=1,Success=0,BadWindow=3,NotifyNormal=0,XK_w='w',XK_a='a',XK_s='s',XK_d='d'};
struct XKeyboard {static U32 keycodeToKeysym(U32 k, U32){return k;}};
struct KNativeSystem {
 static KNativeSystem* getCurrentInput() { static KNativeSystem input; return &input; }
 void getMousePos(S32* x,S32* y,bool=true) { *x=597; *y=408; }
};
struct BString : std::string {void append(U32,int){}};
void klog(const char*) {}
struct DisplayData {U32 displayId=1;};
using DisplayDataPtr=std::shared_ptr<DisplayData>;
struct Window;
using XWindowPtr=std::shared_ptr<Window>;
struct Window : std::enable_shared_from_this<Window> {
 U32 id;
 bool visible=true,focused=false;
 XWindowPtr parent;
 std::vector<int> events;
 Window(U32 id,XWindowPtr p):id(id),parent(p){}
 XWindowPtr getParent(){return parent;}
 bool mapped(){return visible;}
 U32 width(){return 640;}
 U32 height(){return 480;}
 bool isThisAndAncestorsMapped(){return visible&&(!parent||parent->isThisAndAncestorsMapped());}
 int unmapWindow(){visible=false;return Success;}
 XWindowPtr getWindowFromPoint(S32,S32){return shared_from_this();}
 void focusIn(){assert(!focused); focused=true;events.push_back(100);}
 void focusOut(){assert(focused); focused=false;events.push_back(-100);}
 void keyScreenCoords(U32 k,S32,S32,bool down){assert(focused);events.push_back(down?int(k):-int(k));}
};
struct XServer {
 XServer* server=this;
 BOXEDWINE_MUTEX windowsMutex;
 std::array<XWindowPtr,10> windows;
 XWindowPtr root, pointerWindow;
 U32 grabbedId=0;bool trace=false;
 void ungrabPointer(int,int=0,int=0){}
 void pointerMoved(const XWindowPtr&,const XWindowPtr&,S32,S32,U32){}
 XWindowPtr getWindow(U32 id) {BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(windowsMutex);return windows.at(id);}
 XWindowPtr make(U32 id,XWindowPtr p={}) {return windows.at(id)=std::make_shared<Window>(id,p);}
 U32 setInputFocus(const DisplayDataPtr&,U32,U32,U32,bool=false);
 int unmapWindow(const DisplayDataPtr&,const XWindowPtr&);
 void key(U32,bool);
"""
tail=r"""
int main(){
 XServer s;
 s.root=s.make(2); s.pointerWindow=s.root;
 auto game=s.make(3,s.root), logo=s.make(4,s.root), legal=s.make(5,s.root);
 auto focus=[&](const XWindowPtr& window,U32 mode){assert(s.setInputFocus({},window->id,mode,0)==Success);};
 auto hide=[&](const XWindowPtr& window){assert(s.unmapWindow({},window)==Success);};
 focus(game,2);focus(logo,2);
 hide(logo);
 bool reverted=s.keyboardFocus()==2 && !logo->focused;
 s.key(9,true); s.key(9,false);
 bool hidden=logo->events==std::vector<int>{100,-100};
 focus(legal,2);
 hide(logo);
 bool preserved=s.keyboardFocus()==((U64(2)<<32)|5) && legal->focused;
 focus(game,2);hide(legal);
 bool current=game->focused;
 auto movie=s.make(6,s.root),child=s.make(7,movie);
 focus(child,2);s.key('w',true);hide(movie);
 bool nested=!child->focused && s.root->focused && child->events==std::vector<int>{100,'w',-'w',-100};
 s.key('w',false);
 movie->visible=true; focus(movie,1);hide(movie);
 bool pointer=s.keyboardFocus()==PointerRoot;
 movie->visible=true; focus(movie,0);hide(movie);
 bool none=s.keyboardFocus()==None;
 // Delay an obsolete focus restore from the first Bink close until
 // the next full-screen movie is already active. Only the movie wins.
 auto d=std::make_shared<DisplayData>();
 assert(!s.setInputFocus(d,game->id,2,0));
 k1intro::startup.opened("/mnt/drive_k/movies/other.bik");
 assert(!k1intro::startup.movies.load());
 k1intro::startup.opened("/mnt/drive_k/MOVIES/BioLogo.BIK");
 assert(k1intro::startup.movies.load());
 movie->visible=true;
 focus(movie,2);
 assert(!s.setInputFocus(d,game->id,2,0) && movie->focused);
 hide(movie);
 assert(s.root->focused && !s.setInputFocus(d,game->id,2,0) && game->focused);
 movie->visible=true;
 focus(movie,2);
 k1intro::startup.swap();
 assert(!s.setInputFocus(d,game->id,2,0) && game->focused);
 bool race=true;
 for(int i=0;i<120;i++){
   movie->visible=true;focus(movie,2);
   std::thread switching([&]{focus(game,2);});
   hide(movie); switching.join();
   race &= game->focused && !movie->focused;
 }
 std::cout<<"restoreParent="<<reverted<<" noHiddenEscape="<<hidden<<" preserveNew="<<preserved
          <<" current="<<current<<" nested="<<nested<<" pointerRoot="<<pointer<<" none="<<none<<" concurrent="<<race<<"\n";
 return reverted&&hidden&&preserved&&current&&nested&&pointer&&none&&race?0:1;
}
""".replace('U64(2)', 'static_cast<U64>(2)')

def generated_cpp(root,patch=None):
    folder = root/'source/x11'
    header=(folder/'xserver.h').read_text()
    source=(folder/'xserver.cpp').read_text()
    if patch:
        source=patch(source)
    def block(sig):
        start=source.index(sig)
        return source[start:source.index("\n}",start)+2]+"\n"
    fields=header[header.index('U64 keyboardFocus()'):header.index('XWindowPtr selectionWindow;')]
    fields+=header[header.index('BOXEDWINE_MUTEX keyboardMutex;'):header.index('void pointerMovedParentToChild(')]
    return (head+fields+'\n};\n'+block('void XServer::sendDirections(')+block('U32 XServer::setInputFocus(')+
            block('void XServer::key(')+block('int XServer::unmapWindow(')+tail)

def check(source):
    with tempfile.TemporaryDirectory(prefix="revert-") as folder:
        path=Path(folder)/'test.cpp'
        path.write_text(source)
        exe=path.with_suffix('')
        subprocess.run([os.environ.get("CXX","g++"),"-std=c++17","-pthread","-I",Path(__file__).resolve().parents[1]/"pc",str(path),"-o",str(exe)],check=True)
        return subprocess.run([str(exe)],timeout=15).returncode

if __name__ == "__main__":
    from test_k1_focus import generate
    with tempfile.TemporaryDirectory(prefix="revert-src-") as folder:
        tmp = Path(folder)
        generate(Path(sys.argv[1]).resolve(), tmp)
        raise SystemExit(check(generated_cpp(tmp, None)))
