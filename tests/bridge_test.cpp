// SPDX-License-Identifier: GPL-2.0-or-later
// Test the production GL bridge and final scaler offscreen. Substitute only
// the Direct3D pass, which has its own Windows WARP test.
#define GL_GLEXT_PROTOTYPES
#include <SDL.h>
#include <SDL_opengl.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <new>
auto ext_glBindBuffer=&glBindBuffer;
auto ext_glGenFramebuffers=&glGenFramebuffers;
auto ext_glBindFramebuffer=&glBindFramebuffer;
auto ext_glFramebufferTexture2D=&glFramebufferTexture2D;
auto ext_glCheckFramebufferStatus=&glCheckFramebufferStatus;
auto ext_glGenRenderbuffers=&glGenRenderbuffers;
auto ext_glBindRenderbuffer=&glBindRenderbuffer;
auto ext_glRenderbufferStorage=&glRenderbufferStorage;
auto ext_glGetRenderbufferParameteriv=&glGetRenderbufferParameteriv;
auto ext_glFramebufferRenderbuffer=&glFramebufferRenderbuffer;
int blits=0;
auto ext_glBlitFramebuffer=+[](GLint a,GLint b,GLint c,GLint d,GLint x,GLint y,GLint z,GLint w,
                              GLbitfield mask,GLenum filter) {
    ++blits;
    glBlitFramebuffer(a,b,c,d,x,y,z,w,mask,filter);
};
void klog(const char* fmt,...) {
    va_list args;
    va_start(args,fmt);
    std::vprintf(fmt,args);
    std::puts("");
    va_end(args);
}
#include "../pc/k1_bridge.hpp"
int calls=0;
bool expectDepth=true,fail=false;
long k1Filter(int w,int h,unsigned char* rgba,const float* z,float strength) noexcept {
    assert(w>0&&h>0&&strength==1.f);
    if(expectDepth)assert(z&&z[17]>.749f&&z[17]<.751f);
    else assert(!z);
    ++calls;
    if(fail)return -1;
    for(int i=0;i<w*h;++i){
        assert(rgba[i*4]==255&&rgba[i*4+1]==0&&rgba[i*4+2]==0);
        rgba[i*4]=0;
        rgba[i*4+1]=(i/w<h/2)?255:0;
        rgba[i*4+2]=(i/w<h/2)?0:255;
    }
    return 0;
}
void pixel(int x,int y,int r,int g,int b) {
    unsigned char p[4]{};
    glReadPixels(x,y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,p);
    assert(p[0]==r&&p[1]==g&&p[2]==b);
}
GLint integer(GLenum field) {
    GLint value=0;
    glGetIntegerv(field,&value);
    return value;
}
GLfloat scalar(GLenum field) {
    GLfloat value=0;
    glGetFloatv(field,&value);
    return value;
}
void checkFallback(const std::filesystem::path& state) {
    const auto pref=state/"K1-graphics.txt";
    // Default, interrupted setup, malformed preference, and a stale DX
    // failure racing with a later successful controller selection.
    k1video::start(state);
    assert(k1video::enhanced.load());
    for(const std::string& text:std::initializer_list<std::string>{
            "","Bogus","Remastered-but-truncated","Classic\r\n",
            "Remastered\nClassic",std::string("Remastered\0!",12)}) {
        std::ofstream(pref,std::ios::binary)<<text;
        k1video::start(state);
        assert(!k1video::enhanced.load());
    }
    std::ofstream(pref,std::ios::binary)<<"Remastered\r\n";
    k1video::start(state);
    assert(k1video::enhanced.load());
    unsigned stale=k1video::revision.load();
    k1video::toggle();
    k1video::toggle();
    assert(!k1video::fallback(stale));
    k1video::start(state);
    assert(k1video::enhanced.load());

    // Fail after the frame readback. Badge rendering must not keep allocating
    // and retrying while in Classic, even if the switch happened this frame.
    K1Effects fx;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    ext_glGenFramebuffers=+[](GLsizei,GLuint*){throw std::bad_alloc();};
    assert(!fx.prepare(640,480));
    int after=calls;
    assert(!fx.show&&fx.rgba.empty()&&fx.z.empty()&&!k1video::enhanced.load());
    assert(!fx.prepare(640,480)&&calls==after&&fx.rgba.empty());
    ext_glGenFramebuffers=&glGenFramebuffers;
    k1video::start(state);
    assert(!k1video::enhanced.load());
    k1video::toggle();
    assert(fx.prepare(640,480));

    // Resize succeeds, then attaching the target fails. Returning to the
    // previous dimensions has to rebuild the target before a blit.
    auto incomplete=+[](GLenum)->GLenum{return GL_FRAMEBUFFER_UNSUPPORTED;};
    ext_glCheckFramebufferStatus=incomplete;
    assert(!fx.prepare(800,600)&&!fx.width&&!fx.height);
    ext_glCheckFramebufferStatus=&glCheckFramebufferStatus;
    k1video::start(state);
    assert(!k1video::enhanced.load());
    k1video::toggle();
    assert(fx.prepare(640,480));
    glBindTexture(GL_TEXTURE_2D,fx.texture);
    GLint actual=0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&actual);
    assert(actual==640);
    glBindTexture(GL_TEXTURE_2D,0);

    K1Scale classic;
    assert(classic.allocateClassic(640,480));
    ext_glCheckFramebufferStatus=incomplete;
    assert(!classic.allocateClassic(800,600)&&!classic.width&&!classic.height);
    ext_glCheckFramebufferStatus=&glCheckFramebufferStatus;
    assert(classic.allocateClassic(640,480));
    // Simulate a driver retaining the previous renderbuffer after a failed
    // allocation. Framebuffer status would still report COMPLETE.
    ext_glRenderbufferStorage=+[](GLenum,GLenum,GLsizei,GLsizei){};
    assert(!classic.allocateClassic(800,600)&&!classic.width&&!classic.height);
    ext_glRenderbufferStorage=&glRenderbufferStorage;
    assert(classic.allocateClassic(800,600));
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    assert(glGetError()==GL_NO_ERROR);
}
int main(){
    if(SDL_Init(SDL_INIT_VIDEO))return 1;
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,24);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
    auto w=SDL_CreateWindow("K1",0,0,1024,768,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
    if(!w)return 2;
    auto ctx=SDL_GL_CreateContext(w);
    if(!ctx)return 3;
    const auto state=std::filesystem::temp_directory_path()/
        ("k1-bridge-"+std::to_string(SDL_GetPerformanceCounter()));
    assert(std::filesystem::create_directory(state));
    k1video::start(state);
    std::puts((const char*)glGetString(GL_VERSION));
    GLuint tex=0,pbo[2]{},offscreen[2]{},rb=0;
    glGenTextures(1,&tex);
    glBindTexture(GL_TEXTURE_2D,tex);
    glGenFramebuffers(2,offscreen);
    glGenBuffers(2,pbo);
    glGenRenderbuffers(1,&rb);
    glBindRenderbuffer(GL_RENDERBUFFER,rb);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,32,32);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,offscreen[0]);
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    assert(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    std::vector<float> cursor(1024*768,1.f);
    for(int i=0;i<1024;++i)cursor[i]=.92f+float(i)*.00001f;
    assert(!k1scene::populated(cursor));
    K1Scale scale;
    const GLint maxStack=integer(GL_MAX_CLIENT_ATTRIB_STACK_DEPTH);
    for(int wid: {640,1024,800}){
        int h=wid*3/4;
        glClearColor(1.f,0,0,1.f);
        glClearDepth(.75);
        glClear(GL_DEPTH_BUFFER_BIT|GL_COLOR_BUFFER_BIT);
        glViewport(0,0,wid,h);
        glEnable(GL_SCISSOR_TEST);
        glScissor(wid/2,0,wid/2,h);
        glClearDepth(.9);
        glClear(GL_DEPTH_BUFFER_BIT);

        // The host may run while every guest client attribute slot is in use.
        for(int i=0;i<maxStack;++i)glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
        glPixelTransferf(GL_DEPTH_SCALE,.25f);
        glPixelTransferf(GL_RED_SCALE,.25f);
        glPixelTransferf(GL_BLUE_BIAS,.5f);
        glPixelStorei(GL_PACK_SKIP_ROWS,13);
        glPixelStorei(GL_UNPACK_ROW_LENGTH,99);
        glBindBuffer(GL_PIXEL_PACK_BUFFER,pbo[0]);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER,pbo[1]);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,offscreen[1]);
        k1BeforeClear(GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);
        assert(k1scene::currentDepth().ready);
        assert(integer(GL_READ_FRAMEBUFFER_BINDING)==GLint(offscreen[1]));
        glDisable(GL_SCISSOR_TEST);
        glClearDepth(1.);
        glClear(GL_DEPTH_BUFFER_BIT);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,offscreen[0]);
        k1BeforeClear(GL_COLOR_BUFFER_BIT);
        glClear(GL_COLOR_BUFFER_BIT);
        assert(k1scene::currentDepth().ready);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0,0,3,4);
        blits=0;
        scale.present(w,wid,h);
        assert(!k1scene::currentDepth().ready);
        assert(blits==1&&!scale.fbo);
        assert(integer(GL_READ_FRAMEBUFFER_BINDING)==GLint(offscreen[1]));
        assert(integer(GL_DRAW_FRAMEBUFFER_BINDING)==GLint(offscreen[0]));
        assert(integer(GL_PIXEL_PACK_BUFFER_BINDING)==GLint(pbo[0]));
        assert(integer(GL_PIXEL_UNPACK_BUFFER_BINDING)==GLint(pbo[1]));
        assert(integer(GL_PACK_SKIP_ROWS)==13);
        assert(integer(GL_UNPACK_ROW_LENGTH)==99);
        assert(integer(GL_TEXTURE_BINDING_2D)==GLint(tex));
        assert(integer(GL_CLIENT_ATTRIB_STACK_DEPTH)==maxStack);
        assert(scalar(GL_DEPTH_SCALE)==.25f&&scalar(GL_RED_SCALE)==.25f&&scalar(GL_BLUE_BIAS)==.5f);
        assert(glIsEnabled(GL_SCISSOR_TEST));
        glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
        for(int i=0;i<maxStack;++i)glPopClientAttrib();
        glPixelTransferf(GL_DEPTH_SCALE,1);
        glPixelTransferf(GL_RED_SCALE,1);
        glPixelTransferf(GL_BLUE_BIAS,0);
        pixel(0,0,0,255,0);
        pixel(1023,767,0,0,255);
        assert(glGetError()==GL_NO_ERROR);
    }

    // Color only. Test bars, orientation and write-mask restoration on a
    // non-4:3 frame, including a guest which disabled color channels.
    expectDepth=false;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    glColorMask(GL_FALSE,GL_TRUE,GL_FALSE,GL_TRUE);
    scale.present(w,640,360);
    GLboolean mask[4];
    glGetBooleanv(GL_COLOR_WRITEMASK,mask);
    assert(!mask[0]&&mask[1]&&!mask[2]&&mask[3]);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    pixel(500,95,0,0,0);
    pixel(500,96,0,255,0);
    pixel(500,671,0,0,255);
    pixel(500,672,0,0,0);
    assert(calls==4&&glGetError()==GL_NO_ERROR);

    k1video::toggle();
    glClear(GL_COLOR_BUFFER_BIT);
    scale.present(w,640,480);
    assert(calls==4&&!k1video::enhanced.load());
    // Once the mode badge expires, Classic uses no readback or filter.
    scale.effects.badgeAt=SDL_GetTicks()-2100;
    for(int wid:{640,800,1024,320}) {
        glClear(GL_COLOR_BUFFER_BIT);
        blits=0;
        scale.present(w,wid,wid*3/4);
        assert(blits==(wid==1024?0:2));
        assert(integer(GL_RENDERBUFFER_BINDING)==GLint(rb));
        pixel(1023,767,255,0,0);
        assert(calls==4&&glGetError()==GL_NO_ERROR);
    }

    // Movie-to-credits transition. The X drawable shrinks but the emulated
    // display, real viewport and host buffer keep their original size.
    glViewport(0,0,1024,768);
    glClearColor(1,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0,288,640,240);
    glClearColor(0,0,1,1);
    glClear(GL_COLOR_BUFFER_BIT);
    glScissor(0,528,640,240);
    glClearColor(0,1,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    blits=0;
    scale.present(w,1024,768,640,480);
    assert(blits==2&&glIsEnabled(GL_SCISSOR_TEST));
    glDisable(GL_SCISSOR_TEST);
    pixel(10,12,0,0,255);
    pixel(1000,12,0,0,255);
    pixel(10,755,0,255,0);
    pixel(1000,755,0,255,0);
    glClearColor(1,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    blits=0;
    scale.present(w,1024,768,1024,768);
    glViewport(0,0,512,384);
    scale.present(w,1024,768,640,480);
    assert(!blits&&glGetError()==GL_NO_ERROR);
    glViewport(0,0,1024,768);
    pixel(1000,755,255,0,0);

    // A failed D3D transfer must leave a usable Classic frame and allow retry.
    k1video::toggle();
    fail=true;
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    scale.present(w,640,480);
    assert(!k1video::enhanced.load()&&calls==5);
    k1video::start(state);
    assert(!k1video::enhanced.load());
    pixel(500,100,255,0,0);
    k1video::toggle();
    fail=false;
    glClear(GL_COLOR_BUFFER_BIT);
    scale.present(w,640,480);
    assert(k1video::enhanced.load()&&calls==6);
    pixel(500,100,0,255,0);
    assert(glGetError()==GL_NO_ERROR);
    std::filesystem::remove(state/"K1-graphics.txt");
    checkFallback(state);
    std::filesystem::remove(state/"K1-graphics.txt");
    std::filesystem::remove(state);
    SDL_GL_DeleteContext(ctx);
    SDL_DestroyWindow(w);
    SDL_Quit();
    std::puts("Color, depth, scaling, state isolation, failed resizes, low memory and DX recovery passed.");
    return 0;
}
