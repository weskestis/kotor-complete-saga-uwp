// SPDX-License-Identifier: GPL-2.0-or-later
// Fixture compiled by test_guest_gl.py. Only CPU, guest memory and GLX
// context decisions are mocked. Array reads and GL state use real Mesa.
#define BOXEDWINE_UWP
#define GL_GLEXT_PROTOTYPES
#include <SDL.h>
#include <SDL_opengl.h>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
using U32=uint32_t;
using U64=uint64_t;
using U8=uint8_t;
constexpr U32 K_PAGE_SIZE=4096,K_PAGE_MASK=4095,True=1,False=0;
struct Memory {
    U8 ram[32768]{};
    U32 copied=0;
    bool canRead(U32 addr,U32 size) {return addr<=sizeof ram&&size<=sizeof ram-addr;}
    void memcpy(void* dst,U32 addr,U32 size) {
        assert(canRead(addr,size));
        std::memcpy(dst,ram+addr,size);
        copied=size;
    }
    U8* getIntPtr(U32 addr){assert(addr<sizeof ram);return ram+addr;}
    void writed(U32 addr,U32 v){assert(canRead(addr,4));std::memcpy(ram+addr,&v,4);}
    U32 readd(U32 addr){U32 v;assert(canRead(addr,4));std::memcpy(&v,ram+addr,4);return v;}
};
struct KThread;
struct CPU {KThread* thread;Memory* memory;U32 arg[5]{};U32 eax=0;};
using XDrawablePtr=U32;
struct XServer {
    static XServer* getServer(){static XServer s;return &s;}
    U32 getDrawable(U32 id){return id;}
};
struct KNativeSystem {
    static KNativeSystem* getOpenGL(){static KNativeSystem s;return &s;}
    static bool getScreenDimensions(U32* w,U32* h){*w=1920;*h=1080;return true;}
    bool glMakeCurrent(KThread*,U32,U32 id){return id!=99;}
};
#define ARG1 cpu->arg[1]
#define ARG2 cpu->arg[2]
#define ARG3 cpu->arg[3]
#define ARG4 cpu->arg[4]
#define pARG4 uintptr_t(ARG4)
#define EAX cpu->eax
#define GL_FUNC(f) f
#define GL_LOG(...)
#define GL_FUNCTION(name,ret,params,args,body,post,log) void pre##name(CPU* cpu){body}
void klog(const char*,...) {}
[[noreturn]] void kpanic(const char*,...) {std::abort();}
GLboolean ARRAY_BUFFER(){GLint id=0;glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&id);return id!=0;}
GLboolean ELEMENT_ARRAY_BUFFER(){return GL_FALSE;}
GLvoid* marshalType(CPU*,GLenum,GLsizei,U32){std::abort();}
U32 getLargestIndexInType(GLenum,GLsizei,GLvoid*);
#include "generated.inc"

int main(){
    assert(!SDL_Init(SDL_INIT_VIDEO));
    auto host=SDL_CreateWindow("GL",0,0,1920,1080,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
    assert(host);
    auto context=SDL_GL_CreateContext(host);
    assert(context);
    KThread thread;
    Memory memory;
    CPU data{&thread,&memory},*cpu=&data;
    // The disabled setting must be legal on the host. Nonzero anisotropy
    // and zero for unrelated parameters (including MAX_LEVEL) still pass.
    ARG1=GL_TEXTURE_2D;
    ARG2=0x84FE;
    for (unsigned v:{2u,0u}) {
        ARG3=v;
        testTexParameteri(cpu);
        GLint observed=-1;
        glGetTexParameteriv(GL_TEXTURE_2D,0x84FE,&observed);
        assert(observed==int(v?v:1)&&glGetError()==GL_NO_ERROR);
    }
    ARG2=GL_TEXTURE_MAX_LEVEL;
    ARG3=0;
    testTexParameteri(cpu);
    GLint level=-1;
    glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,&level);
    assert(level==0&&glGetError()==GL_NO_ERROR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,1000);
    ARG2=1;ARG3=11;
    gl_common_XMakeCurrent(cpu);
    assert(EAX&&thread.currentContext==11);
    for(int width:{1024,256}) {
        ARG1=ARG2=0;ARG3=width;ARG4=width*3/4;
        glcommon_glViewport(cpu);
        GLint vp[4]{};
        glGetIntegerv(GL_VIEWPORT,vp);
        assert(!vp[0]&&!vp[1]&&vp[2]==width&&vp[3]==width*3/4);
    }
    auto query=[&](GLenum field,U32 address) {
        memory.writed(64,128);
        memory.writed(128,0xcafe);
        ARG1=field;ARG2=64;
        glcommon_glGetPointerv(cpu);
        assert(memory.readd(64)==address&&memory.readd(128)==0xcafe);
    };
    // Place the first vertex at a page edge so draw must stage guest data.
    const U32 addr=4092;
    glVertexPointer(3,GL_FLOAT,16,marshalVetextPointer(cpu,3,GL_FLOAT,16,addr));
    ARG1=GL_VERTEX_ARRAY;
    k1EnableClient(cpu);
    query(GL_VERTEX_ARRAY_POINTER,addr);
    ARG1=2;
    preArrayElement(cpu);
    assert(memory.copied==44);
    ARG1=GL_VERTEX_ARRAY;
    glcommon_glDisableClientState(cpu);
    memory.copied=0;
    updateVertexPointers(cpu,7);
    assert(!memory.copied);
    k1EnableClient(cpu);
    GLuint vbo;
    glGenBuffers(1,&vbo);
    glBindBuffer(GL_ARRAY_BUFFER,vbo);
    updateVertexPointers(cpu,5);
    GLint bound=0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&bound);
    assert(GLuint(bound)==vbo&&memory.copied==76);
    memory.copied=0;
    ARG1=GL_TRIANGLES;ARG2=0;ARG3=GL_UNSIGNED_BYTE;ARG4=0;
    glcommon_glDrawElements(cpu);
    ARG2=10;ARG3=0;
    preDrawArrays(cpu);
    assert(!memory.copied);
    ARG1=GL_CLIENT_VERTEX_ARRAY_BIT;
    k1tex::push(cpu);
    glVertexPointer(3,GL_FLOAT,16,marshalVetextPointer(cpu,3,GL_FLOAT,16,24));
    query(GL_VERTEX_ARRAY_POINTER,24);
    marshalColorPointer(cpu,4,GL_UNSIGNED_BYTE,0,12);
    marshalNormalPointer(cpu,GL_FLOAT,0,16);
    marshalEdgeFlagPointer(cpu,0,20);
    marshalIndexPointer(cpu,GL_FLOAT,0,28);
    marshalTexCoordPointer(cpu,2,GL_FLOAT,8,32);
    query(GL_COLOR_ARRAY_POINTER,12);
    query(GL_NORMAL_ARRAY_POINTER,16);
    query(GL_EDGE_FLAG_ARRAY_POINTER,20);
    query(GL_INDEX_ARRAY_POINTER,28);
    query(GL_TEXTURE_COORD_ARRAY_POINTER,32);
    k1tex::pop(cpu);
    query(GL_VERTEX_ARRAY_POINTER,addr);
    query(GL_COLOR_ARRAY_POINTER,0);
    ARG2=1;ARG3=99;
    gl_common_XMakeCurrent(cpu);
    assert(!EAX&&thread.currentContext==11);
    ARG2=ARG3=1;ARG4=99;
    gl_common_XMakeContextCurrent(cpu);
    assert(!EAX&&thread.currentContext==11);
    query(GL_VERTEX_ARRAY_POINTER,addr);
    ARG2=ARG3=1;ARG4=12;
    gl_common_XMakeContextCurrent(cpu);
    assert(EAX&&thread.currentContext==12);
    query(GL_VERTEX_ARRAY_POINTER,0);
    ARG2=1;ARG3=11;
    gl_common_XMakeCurrent(cpu);
    query(GL_VERTEX_ARRAY_POINTER,addr);
    assert(glGetError()==GL_NO_ERROR);
    k1tex::destroy(12);
    k1tex::destroy(11);
    SDL_GL_DeleteContext(context);
    SDL_DestroyWindow(host);
    SDL_Quit();
    std::puts("UWP viewport, GLX bind, range, client-array lifetime and pointer queries passed.");
}
