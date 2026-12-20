// SPDX-License-Identifier: GPL-2.0-or-later
// Included in sdlgl.cpp after SDL_opengl and the loaded GL entry points.
// The guest retains ownership of its GL state and swapchain. A GL texture
// in this context carries the filtered result back to the final scale blit.
#pragma once
#include "k1_visual.hpp"
#include <vector>
long k1Filter(int,int,unsigned char*,const float*,float) noexcept;

// The game clears depth between the world and the HUD. Sampling only at
// swap loses the entire room and leaves a 32 x 32 mouse cursor.
namespace k1scene {
inline bool populated(const std::vector<float>& samples) {
    size_t count=0,valid=0;
    float lo=1.f,hi=0.f;
    for(size_t i=0;i<samples.size();i+=73) {
        float v=samples[i];
        ++count;
        if(v>0.00001f && v<0.999999f) {
            ++valid;
            if(v<lo)lo=v;
            if(v>hi)hi=v;
        }
    }
    return valid*100>=count*3 && hi-lo>0.0001f;
}
struct Depth {
    SDL_GLContext owner=nullptr;
    int w=0,h=0;
    bool ready=false;
    std::vector<float> values;
    void before(unsigned mask) noexcept {
        if(mask & GL_COLOR_BUFFER_BIT) { ready=false;return; }
        if(!(mask & GL_DEPTH_BUFFER_BIT)||!k1video::enhanced.load()||!ext_glBindBuffer)return;
        auto current=SDL_GL_GetCurrentContext();
        if(!current||(ready&&owner==current))return;
        GLint vp[4]{},bits=0,draw=0,read=0,samples=0;
        glGetIntegerv(GL_VIEWPORT,vp);
        if(vp[0]||vp[1]||vp[2]<320||vp[3]<200||vp[2]>3840||vp[3]>2160)return;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
        if(draw||read)return;
        glGetIntegerv(GL_DEPTH_BITS,&bits);
        glGetIntegerv(GL_SAMPLES,&samples);
        if(!bits||samples>1)return;
        ready=false;
        w=vp[2];h=vp[3];
        try { values.resize(size_t(w)*h); } catch(...) { return; }
        GLint pack=0;
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);
        glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
        ext_glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        glPixelStorei(GL_PACK_ALIGNMENT,4);
        glPixelStorei(GL_PACK_ROW_LENGTH,0);
        glPixelStorei(GL_PACK_SKIP_PIXELS,0);
        glPixelStorei(GL_PACK_SKIP_ROWS,0);
        glPixelStorei(GL_PACK_SWAP_BYTES,GL_FALSE);
        glReadPixels(0,0,w,h,GL_DEPTH_COMPONENT,GL_FLOAT,values.data());
        glPopClientAttrib();
        ext_glBindBuffer(GL_PIXEL_PACK_BUFFER,pack);
        owner=current;
        ready=populated(values);
    }
    const float* consume(int width,int height) {
        const bool good=ready&&w==width&&h==height&&owner==SDL_GL_GetCurrentContext();
        ready=false;
        return good?values.data():nullptr;
    }
};
inline Depth& currentDepth(){static thread_local Depth saved;return saved;}
}
void k1BeforeClear(unsigned mask) noexcept { k1scene::currentDepth().before(mask); }

struct K1Effects {
    GLuint framebuffer=0, texture=0;
    int width=0,height=0;
    unsigned seen=0, frames=0;
    Uint32 badgeAt=0;
    bool show=false;
    std::vector<unsigned char> rgba;
    std::vector<float> z;
    // The display and guest can use different pack/unpack strides and PBOs.
    struct ClientState {
        GLint readFbo=0,drawFbo=0,pack=0,unpack=0,binding=0,readBuffer=0,drawBuffer=0;
        GLboolean scissor=GL_FALSE;
        ClientState(){
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&readFbo);
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&drawFbo);
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);
            glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding);
            scissor=glIsEnabled(GL_SCISSOR_TEST);
            glDisable(GL_SCISSOR_TEST);
            ext_glBindFramebuffer(GL_FRAMEBUFFER,0);
            glGetIntegerv(GL_READ_BUFFER,&readBuffer);
            glGetIntegerv(GL_DRAW_BUFFER,&drawBuffer);
            glReadBuffer(GL_BACK);
            glDrawBuffer(GL_BACK);
            glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
            ext_glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
            ext_glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
            glPixelStorei(GL_PACK_ALIGNMENT,4);
            glPixelStorei(GL_UNPACK_ALIGNMENT,4);
            glPixelStorei(GL_PACK_ROW_LENGTH,0);
            glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
            glPixelStorei(GL_PACK_SKIP_PIXELS,0);
            glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
            glPixelStorei(GL_PACK_SKIP_ROWS,0);
            glPixelStorei(GL_UNPACK_SKIP_ROWS,0);
            glPixelStorei(GL_PACK_SWAP_BYTES,GL_FALSE);
        }
        ~ClientState() {
            glPopClientAttrib();
            ext_glBindBuffer(GL_PIXEL_PACK_BUFFER,pack);
            ext_glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
            glBindTexture(GL_TEXTURE_2D,binding);
            ext_glBindFramebuffer(GL_FRAMEBUFFER,0);
            glReadBuffer(readBuffer);
            glDrawBuffer(drawBuffer);
            ext_glBindFramebuffer(GL_READ_FRAMEBUFFER,readFbo);
            ext_glBindFramebuffer(GL_DRAW_FRAMEBUFFER,drawFbo);
            if(scissor)glEnable(GL_SCISSOR_TEST);
        }
    };
    void disable(const char* why,long hr=0) {
        k1video::enhanced.store(false);
        klog("K1: Direct3D 11 unavailable (%s, %x), retaining Classic",why,(unsigned)hr);
        badgeAt=SDL_GetTicks();show=true;
    }
    void apply(int w,int h) {
        const float* world=k1scene::currentDepth().consume(w,h);
        if(w<320||h<200||w>3840||h>2160)return;
        unsigned n=k1video::revision.load();
        if(n!=seen){seen=n;show=true;badgeAt=SDL_GetTicks();frames=0;}
        if(show && Uint32(SDL_GetTicks()-badgeAt)>2000)show=false;
        bool enabled=k1video::enhanced.load();
        if(!enabled&&!show)return;
        if(!ext_glBindBuffer||!ext_glBindFramebuffer||!ext_glBlitFramebuffer||
           !ext_glFramebufferTexture2D||!ext_glCheckFramebufferStatus||!ext_glGenFramebuffers) {
            if(enabled)disable("missing GL transport");
            return;
        }
        const auto started=SDL_GetPerformanceCounter();
        try {
            rgba.resize(size_t(w)*h*4);
            ClientState state;
            GLint samples=0,bits=0;
            glGetIntegerv(GL_SAMPLES,&samples);
            if(samples>1){ if(enabled)disable("multisampling active");return; }
            glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
            if(enabled) {
                glGetIntegerv(GL_DEPTH_BITS,&bits);
                if(bits>0&&!world) {
                    z.resize(size_t(w)*h);
                    glReadPixels(0,0,w,h,GL_DEPTH_COMPONENT,GL_FLOAT,z.data());
                    if(k1scene::populated(z))world=z.data();
                }
                long hr=k1Filter(w,h,rgba.data(),world,1.f);
                if(hr<0){disable("D3D device or transfer",hr);enabled=false;}
            }
            if(show)k1video::badge(rgba.data(),w,h,enabled);
            if(!framebuffer)ext_glGenFramebuffers(1,&framebuffer);
            if(!texture)glGenTextures(1,&texture);
            if(!framebuffer||!texture){if(enabled)disable("texture allocation");return;}
            glBindTexture(GL_TEXTURE_2D,texture);
            if(w!=width||h!=height) {
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
                ext_glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);
                ext_glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
                if(ext_glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){
                    if(enabled)disable("unavailable framebuffer");
                    return;
                }
                width=w;height=h;
            }
            glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
            ext_glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
            ext_glBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer);
            glReadBuffer(GL_COLOR_ATTACHMENT0);
            ext_glBlitFramebuffer(0,0,w,h,0,0,w,h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
            ++frames;
            if(enabled&&(frames==1||frames%600==0)){
                auto ms=(SDL_GetPerformanceCounter()-started)*1000/SDL_GetPerformanceFrequency();
                klog("K1 Direct3D 11 pass %ux%u, %u ms, frame %u, depth %u",unsigned(w),unsigned(h),unsigned(ms),frames,unsigned(world!=nullptr));
            }
        } catch(...) { disable("insufficient memory"); }
    }
};
