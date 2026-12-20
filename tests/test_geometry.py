#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile the actual generated XWindow methods against a small event model.

Usage: python3 test_geometry.py /path/to/installed/Boxedwine
The argument may be the path to source/x11/xwindow.cpp itself.
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

head=r"""
#include <memory>
#include <vector>
#include <cassert>
#include <iostream>
#include <functional>
#include <type_traits>
using S32=int;using U32=unsigned;using Drawable=unsigned;
enum {None=0,Success=0,InputOnly=2,False=0,ReparentNotify=21,ConfigureNotify=22,BadMatch=8,StructureNotifyMask=1<<17,SubstructureNotifyMask=1<<19};
struct XEvent{ int type; struct Info{U32 type,display,window,parent,event,serial,border_width,above;S32 x,y,width,height,override_redirect; } xconfigure,xreparent; };
struct BString{ void append(U32,int){} void operator+=(const char*){} const char* c_str(){return "";} };
void klog(const char*){}
struct FakeDisplay{
 int displayAddress=1,displayId=1; U32 getNextEventSerial(){return queue.size()+1;}
 std::vector<XEvent> queue; void putEvent(const XEvent& e){queue.push_back(e);}
};
using DisplayDataPtr=std::shared_ptr<FakeDisplay>;
struct XServer{
 bool trace=false;
 static XServer* getServer(){static XServer s; return &s;}
 DisplayDataPtr display=std::make_shared<FakeDisplay>();
 U32 parentMask=0;
 void iterateEventMask(U32 id,U32 mask,std::function<void(const DisplayDataPtr&)> cb){
   if(((id==1?parentMask:U32(StructureNotifyMask))&mask)!=0) cb(display);
 }
};
struct XWindow;
using XWindowPtr=std::shared_ptr<XWindow>;
struct KNativeSystem{ static void moveWindow(const XWindowPtr&){} };
struct XWindow:std::enable_shared_from_this<XWindow>{
 XWindowPtr parent;
 U32 id=0,w=1,h=1,c_class=1,border_width=0; S32 left=0,top=0;
 struct {int override_redirect=0;} attributes;
 bool isMapped=true;
 U32 width(){return w;} U32 height(){return h;}
 void setSize(U32 x,U32 y){w=x;h=y;}
 int reparentWindow(const XWindowPtr&,S32,S32);
 void removeFromParent(){} void addToParent(){}
 void mapWindow(){isMapped=true;} void unmapWindow(){isMapped=false;}
 XWindowPtr previousSibling(){return nullptr;}
 int moveResize(S32,S32,U32,U32);
 void configureNotify();
 XWindowPtr getWindowFromPoint(S32 screenX, S32 screenY);
 void screenToWindow(S32& x, S32& y);
 void windowToScreen(S32& x, S32& y);
 bool isTransient(){return false;}
 std::vector<XWindowPtr> children;
 void iterateMappedChildrenFrontToBack(std::function<bool(const XWindowPtr&)> callback, bool) {
  for (const auto& c:children) if (c->isMapped && !callback(c)) break;
 }
};
"""
tail=r"""
int main(){
 auto server=XServer::getServer();
 auto parent=std::make_shared<XWindow>(), child=std::make_shared<XWindow>();
 parent->id=1; parent->children.push_back(child); child->id=2; child->parent=parent; child->left=-32000; child->top=128;
 auto& q=server->display->queue;
 server->parentMask=StructureNotifyMask;
 child->moveResize(0,0,1024,768);
 bool pos=child->left==0 && child->top==0 && child->width()==1024 && child->height()==768;
 bool hit=parent->getWindowFromPoint(597,408)==child;
 bool single=q.size()==1 && q[0].xconfigure.event==2 && q[0].xconfigure.window==2;
 q.clear(); server->parentMask=SubstructureNotifyMask;
 child->moveResize(12,24,1024,768);
 bool propagated=q.size()==2 && q[0].xconfigure.event==1 && q[0].xconfigure.window==2 && q[1].xconfigure.event==2;
 S32 x=597, y=408;
 child->screenToWindow(x,y);
 bool offsets=child->left==12 && child->top==24 && x==585 && y==384;
 child->windowToScreen(x,y);
 offsets &= x==597 && y==408;
 q.clear(); child->moveResize(12,24,1024,768);
 bool redundant=q.empty();
 q.clear(); child->reparentWindow(parent,0,0);
 bool repar=q.size()==2 && q[0].xreparent.event==1 && q[1].xreparent.event==2 && q[1].xreparent.parent==1;
 parent->children.clear();
 std::cout<<"hitTest="<<hit<<" position="<<pos<<" resizeChild="<<single<<" parentSubscription="<<propagated<<" moveOnly="<<offsets<<" skipIdentical="<<redundant<<" reparent="<<repar<<"\n";
 return hit&&pos&&single&&propagated&&offsets&&redundant&&repar?0:1;
}
"""

def generated_cpp(source):
    def extract(first, next_function):
        start = source.index(first)
        return source[start:source.index(next_function, start)]
    return (head + extract('int XWindow::reparentWindow(', 'void XWindow::setDirty()')
            + extract('void XWindow::configureNotify()', 'int XWindow::configure(')
            + extract('void XWindow::windowToScreen', 'void XWindow::setTextProperty')
            + extract('XWindowPtr XWindow::getWindowFromPoint', 'void XWindow::input2MotionNotify')
            + tail)


def check(source):
    with tempfile.TemporaryDirectory(prefix="xgeometry-") as tmp:
        test = Path(tmp) / "geometry"
        cpp = test.with_suffix(".cpp")
        cpp.write_text(generated_cpp(source))
        subprocess.run([os.getenv("CXX","g++"), "-std=c++17", "-Wall", "-Wextra", "-Werror", "-Wno-unused-but-set-variable",
                        *shlex.split(os.getenv("CXXFLAGS", "")), str(cpp), "-o", str(test)], check=True)
        return subprocess.run([str(test)],timeout=10).returncode


if __name__ == "__main__":
    src = Path(sys.argv[1])
    if src.is_dir():
        src = src / "source/x11/xwindow.cpp"
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pc"))
    from controls import corrected_window
    raise SystemExit(check(corrected_window(src.read_text())))
