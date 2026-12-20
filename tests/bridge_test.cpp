// SPDX-License-Identifier: GPL-2.0-or-later
// Test game-side frame transport offscreen with a deterministic replacement
// for the separate Windows WARP test. SDL_VIDEODRIVER=offscreen works on Mesa.
#define GL_GLEXT_PROTOTYPES
#include <SDL.h>
#include <SDL_opengl.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
auto ext_glBindBuffer=&glBindBuffer;
auto ext_glGenFramebuffers=&glGenFramebuffers;
auto ext_glBindFramebuffer=&glBindFramebuffer;
auto ext_glBlitFramebuffer=&glBlitFramebuffer;
auto ext_glFramebufferTexture2D=&glFramebufferTexture2D;
auto ext_glCheckFramebufferStatus=&glCheckFramebufferStatus;
void klog(const char* fmt,...) {
    va_list args;
    va_start(args,fmt);
    std::vprintf(fmt,args);
    std::puts("");
    va_end(args);
}
#include "../pc/k1_bridge.hpp"
int calls=0;
long k1Filter(int w,int h,unsigned char* rgba,const float* z,float strength) noexcept {
    assert(w*h && z && z[17]>.749f && z[17]<.751f && strength==1.f);
    for(int i=0;i<w*h;++i){
        assert(rgba[i*4]==255 && rgba[i*4+1]==0 && rgba[i*4+2]==0);
        rgba[i*4]=0;
        rgba[i*4+1]=(i/w<h/2)?255:0;
        rgba[i*4+2]=(i/w<h/2)?0:255;
    }
    ++calls;
    return 0;
}
int main(){
    if(SDL_Init(SDL_INIT_VIDEO))return 1;
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,24);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
    auto w=SDL_CreateWindow("K1",0,0,1024,768,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
    if(!w)return 2;
    auto ctx=SDL_GL_CreateContext(w);
    if(!ctx)return 3;
    std::puts((const char*)glGetString(GL_VERSION));
    GLuint tex=0;
    glGenTextures(1,&tex);
    glBindTexture(GL_TEXTURE_2D,tex);
    std::vector<float> cursor(1024*768,1.f);
    for(int i=0;i<1024;++i)cursor[i]=.92f+float(i)*.00001f;
    assert(!k1scene::populated(cursor));
    K1Effects fx;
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
        k1BeforeClear(GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);
        assert(k1scene::currentDepth().ready);
        glDisable(GL_SCISSOR_TEST);
        glClearDepth(1.);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0,0,3,4);
        glPixelStorei(GL_PACK_SKIP_ROWS,13);
        glPixelStorei(GL_UNPACK_ROW_LENGTH,99);
        fx.apply(wid,h);
        assert(!k1scene::currentDepth().ready);
        GLint value=0;
        glGetIntegerv(GL_PACK_SKIP_ROWS,&value);assert(value==13);
        glGetIntegerv(GL_UNPACK_ROW_LENGTH,&value);assert(value==99);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&value);assert(unsigned(value)==tex);
        assert(glIsEnabled(GL_SCISSOR_TEST));
        glDisable(GL_SCISSOR_TEST);
        glPixelStorei(GL_PACK_SKIP_ROWS,0);
        glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
        unsigned char pixel[4]{};
        glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        assert(pixel[0]==0&&pixel[1]==255&&pixel[2]==0);
        glReadPixels(wid-1,h-1,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        assert(pixel[0]==0&&pixel[1]==0&&pixel[2]==255);
        assert(glGetError()==GL_NO_ERROR);
    }
    k1video::toggle();
    fx.apply(640,480);
    assert(calls==3&&!k1video::enhanced.load());
    SDL_GL_DeleteContext(ctx);
    SDL_DestroyWindow(w);
    SDL_Quit();
    std::puts("Color, depth, state isolation, orientation, resizing and Classic bypass passed.");
}
