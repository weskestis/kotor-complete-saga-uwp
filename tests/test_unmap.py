#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Test actual generated XWindow unmap event methods."""
from pathlib import Path
import os
import shlex
import subprocess
import sys
import tempfile
import test_geometry

head=test_geometry.head
head=head[:head.index('struct XEvent')] + r"""
enum {ExposureMask=1<<15, WithdrawnState=0, UnmapNotify=18, Expose=12, InputOutput=1};
struct XEvent {
 struct Info {
  U32 type,serial,send_event,display,event,window;
  union { U32 from_configure; U32 override_redirect; };
 };
 union {Info xmap,xunmap;};
};
""" + head[head.index('struct BString'):]
head=head.replace('struct KNativeSystem{','struct KNativeSystem{ static void showWindow(const XWindowPtr&,bool){}')
head=head.replace("void unmapWindow(){isMapped=false;}",r"""
 int unmapWindow();
 void setDirty(){}
 void setWmState(U32,U32){}
 bool isThisAndAncestorsMapped(){return isMapped;}
 void exposeNofity(const DisplayDataPtr& data, S32, S32, S32, S32, S32){
   XEvent e{}; e.xunmap.type=Expose; e.xunmap.window=id; data->putEvent(e);
 }
""")
tail=r"""
int main(){
 auto server=XServer::getServer();
 auto parent=std::make_shared<XWindow>(), child=std::make_shared<XWindow>();
 parent->id=1; child->id=2; child->parent=parent;
 auto& q=server->display->queue;
 server->parentMask=SubstructureNotifyMask|ExposureMask;
 child->attributes.override_redirect=1;
 child->unmapWindow();
 bool unmap=q.size()==3 && q[0].xunmap.type==UnmapNotify && q[1].xunmap.type==UnmapNotify &&
       q[0].xunmap.event==1 && q[0].xunmap.window==2 && q[1].xunmap.event==2 && q[1].xunmap.window==2 &&
       !q[0].xunmap.from_configure && !q[1].xunmap.from_configure;
 bool expose=q.size()==3 && q[2].xunmap.type==Expose && q[2].xunmap.window==1;
 q.clear();child->unmapWindow();
 bool redundant=q.empty();
 std::cout<<"unmap="<<unmap<<" exposeParent="<<expose<<" skipHidden="<<redundant<<"\n";
 return unmap&&expose&&redundant?0:1;
}
"""

def generated_cpp(source):
    first = source.index("int XWindow::unmapWindow() {")
    last = source.index("int XWindow::reparentWindow(", first)
    return head+source[first:last]+tail

if __name__ == "__main__":
    src = Path(sys.argv[1])
    if src.is_dir():
        src = src / "source/x11/xwindow.cpp"
    test_geometry.generated_cpp=generated_cpp
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pc"))
    from controls import corrected_unmap
    raise SystemExit(test_geometry.check(corrected_unmap(src.read_text())))
