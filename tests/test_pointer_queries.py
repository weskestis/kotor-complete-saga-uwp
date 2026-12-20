#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile the patched Xlib pointer calls against a nested game window tree."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pc"))
from controls import corrected_pointer_queries

HEAD = r"""
#include <array>
#include <cassert>
#include <iostream>
#include <memory>
#include <vector>
#define U32 unsigned int
#define S32 int
enum : unsigned {False=0, True=1, Success=0, BadWindow=3, None=0};
struct KMemory {
    std::array<int,10> values{};
    void writed(U32 addr,U32 value) {values.at(addr)=int(value);}
};
struct CPU {
    KMemory* memory;
    std::array<U32,10> args{};
    U32 eax=0;
};
#define EAX cpu->eax
#define ARG2 cpu->args[2]
#define ARG3 cpu->args[3]
#define ARG4 cpu->args[4]
#define ARG5 cpu->args[5]
#define ARG6 cpu->args[6]
#define ARG7 cpu->args[7]
#define ARG8 cpu->args[8]
#define ARG9 cpu->args[9]
struct KNativeSystem {
    static KNativeSystem* getCurrentInput() {static KNativeSystem s;return &s;}
    int px=100,py=100;
    void getMousePos(S32* x,S32* y){*x=px;*y=py;}
};
struct XWindow;
using XWindowPtr=std::shared_ptr<XWindow>;
struct XWindow : std::enable_shared_from_this<XWindow> {
    U32 id;
    XWindowPtr parent;
    int left,top;
    bool isMapped=true;
    std::vector<std::weak_ptr<XWindow>> children;
    XWindow(U32 id,XWindowPtr p,int x,int y):id(id),parent(p),left(x),top(y){}
    U32 width() const{return 300;}
    U32 height() const{return 250;}
    XWindowPtr getParent() const{return parent;}
    bool isTransient() const{return false;}
    template<typename T> void iterateMappedChildrenFrontToBack(T visit,bool=false){
        for(auto i=children.rbegin();i!=children.rend();++i){
            auto w=i->lock();
            if(w && w->isMapped && !visit(w)) break;
        }
    }
    void screenToWindow(int&,int&);
    void windowToScreen(int&,int&);
    XWindowPtr getWindowFromPoint(int,int);
};
struct XServer {
    static XServer* getServer(){static XServer s;return &s;}
    std::array<XWindowPtr,10> windows;
    XWindowPtr getWindow(U32 id){return windows.at(id);}
    XWindowPtr getRoot(){return windows[1];}
    U32 getInputModifiers(){return 257;}
    void add(U32 id,U32 parent,int x,int y){
        auto w=windows[id]=std::make_shared<XWindow>(id,windows[parent],x,y);
        if(parent) windows[parent]->children.emplace_back(w);
    }
};
"""

TAIL = r"""
int main(){
    auto s=XServer::getServer();
    s->add(1,0,0,0);s->add(2,1,10,20);s->add(3,2,30,40);s->add(4,3,20,10);
    auto query=[&](U32 window,int child,int localX,int localY){
        KMemory out;
        CPU c{&out};
        c.args={0,0,window,3,4,5,6,7,8,9};
        x11_QueryPointer(&c);
        assert(c.eax==True && out.values[3]==1 && out.values[4]==child);
        auto mouse=KNativeSystem::getCurrentInput();
        assert(out.values[5]==mouse->px && out.values[6]==mouse->py);
        assert(out.values[7]==localX && out.values[8]==localY && out.values[9]==257);
    };
    auto translate=[&](U32 src,U32 dst,int x,int y,int child,int localX,int localY){
        KMemory out;
        CPU c{&out};
        c.args={0,0,src,dst,static_cast<U32>(x),static_cast<U32>(y),6,7,8,9};
        x11_TranslateCoordinates(&c);
        assert(c.eax==True && out.values[8]==child);
        assert(out.values[6]==localX && out.values[7]==localY);
    };
    query(1,2,100,100);query(2,3,90,80);query(3,4,60,40);query(4,None,40,30);
    translate(4,1,40,30,2,100,100);translate(1,4,40,50,None,-20,-20);
    s->add(5,1,80,90);
    query(1,5,100,100);query(2,None,90,80);
    translate(1,2,100,100,3,90,80);translate(1,1,100,100,5,100,100);
    s->windows[5]->isMapped=false;
    translate(1,1,100,100,2,100,100);
    KNativeSystem::getCurrentInput()->px=0;
    query(2,None,-10,80);query(1,None,0,100);
    KMemory out;
    CPU c{&out};
    c.args[2]=9;
    x11_QueryPointer(&c);assert(c.eax==False);
    x11_TranslateCoordinates(&c);assert(c.eax==False);
    std::cout<<"Xlib cursor queries, child selection and coordinate translation passed\n";
}
"""


def block(source, signature):
    a = source.index(signature)
    return source[a:source.index("\n}", a) + 2] + "\n"


def run(root):
    src = root / "source/x11"
    window = (src / "xwindow.cpp").read_text(encoding="utf-8")
    calls = corrected_pointer_queries((src / "x11common.cpp").read_text(encoding="utf-8"))
    code = HEAD
    for sig in ("void XWindow::screenToWindow(", "void XWindow::windowToScreen(",
                "XWindowPtr XWindow::getWindowFromPoint("):
        code += block(window, sig)
    for sig in ("static void x11_QueryPointer(", "static void x11_TranslateCoordinates("):
        code += block(calls, sig)
    with tempfile.TemporaryDirectory(prefix="pointer-") as folder:
        source = Path(folder) / "test.cpp"
        exe = source.with_suffix("")
        source.write_text(code + TAIL)
        subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", "-Wall", "-Wextra",
                        "-Werror", str(source), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True, timeout=10)


if __name__ == "__main__":
    run(Path(sys.argv[1]))
