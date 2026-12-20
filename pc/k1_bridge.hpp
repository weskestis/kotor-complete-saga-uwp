// SPDX-License-Identifier: GPL-2.0-or-later
// Included in sdlgl.cpp after SDL_opengl and the loaded GL entry points.
// The guest retains ownership of its GL state and swapchain. A GL texture
// in this context carries the filtered result back to the final scale blit.
#pragma once
#include "k1_visual.hpp"
#include <vector>
long k1Filter(int,int,unsigned char*,const float*,float) noexcept;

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
                bool depth=false;
                if(bits>0) {
                    z.resize(size_t(w)*h);
                    glReadPixels(0,0,w,h,GL_DEPTH_COMPONENT,GL_FLOAT,z.data());
                    for(size_t i=0;i<z.size();i+=73)
                        if(z[i]>0.00001f && z[i]<0.999999f){depth=true;break;}
                }
                long hr=k1Filter(w,h,rgba.data(),depth?z.data():nullptr,1.f);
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
                klog("K1 Direct3D 11 pass %ux%u, %u ms, frame %u",unsigned(w),unsigned(h),unsigned(ms),frames);
            }
        } catch(...) { disable("insufficient memory"); }
    }
};
