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
// KOTOR uses a compatibility context. Both glReadPixels and glTexSubImage2D
// inherit its pixel transfer state. Save only the fields needed for raw RGBA
// and float depth, without borrowing space on the guest's finite attrib stack.
struct PixelState {
    struct Store { GLenum name; GLint neutral; GLint old=0; };
    struct Transfer { GLenum name; GLfloat neutral; GLfloat old=0; };
    Store store[9]={{GL_PACK_ALIGNMENT,4},{GL_PACK_ROW_LENGTH,0},{GL_PACK_SKIP_PIXELS,0},
                    {GL_PACK_SKIP_ROWS,0},{GL_PACK_SWAP_BYTES,GL_FALSE},
                    {GL_UNPACK_ALIGNMENT,4},{GL_UNPACK_ROW_LENGTH,0},
                    {GL_UNPACK_SKIP_PIXELS,0},{GL_UNPACK_SKIP_ROWS,0}};
    Transfer transfer[11]={{GL_DEPTH_SCALE,1},{GL_DEPTH_BIAS,0},{GL_MAP_COLOR,0},
                           {GL_RED_SCALE,1},{GL_GREEN_SCALE,1},{GL_BLUE_SCALE,1},{GL_ALPHA_SCALE,1},
                           {GL_RED_BIAS,0},{GL_GREEN_BIAS,0},{GL_BLUE_BIAS,0},{GL_ALPHA_BIAS,0}};
    GLint pack=0,unpack=0;
    const bool color;
    explicit PixelState(bool withColor):color(withColor) {
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);
        if(pack)ext_glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        if(color) {
            glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
            if(unpack)ext_glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
        }
        for(auto& field:store) {
            if(!color&&field.name==GL_UNPACK_ALIGNMENT)break;
            glGetIntegerv(field.name,&field.old);
            if(field.old!=field.neutral)glPixelStorei(field.name,field.neutral);
        }
        for(auto& field:transfer) {
            if(!color&&field.name==GL_MAP_COLOR)break;
            glGetFloatv(field.name,&field.old);
            if(field.old!=field.neutral)glPixelTransferf(field.name,field.neutral);
        }
    }
    ~PixelState() {
        for(auto& field:transfer) {
            if(!color&&field.name==GL_MAP_COLOR)break;
            if(field.old!=field.neutral)glPixelTransferf(field.name,field.old);
        }
        for(auto& field:store) {
            if(!color&&field.name==GL_UNPACK_ALIGNMENT)break;
            if(field.old!=field.neutral)glPixelStorei(field.name,field.old);
        }
        if(unpack)ext_glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
        if(pack)ext_glBindBuffer(GL_PIXEL_PACK_BUFFER,pack);
    }
};

struct Depth {
    SDL_GLContext owner=nullptr;
    int w=0,h=0;
    bool ready=false;
    std::vector<float> values;
    void before(unsigned mask) noexcept {
        if(!(mask&(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT)))return;
        if(!k1video::enhanced.load()) { ready=false;return; }
        if(!ext_glBindBuffer||!ext_glBindFramebuffer)return;
        auto current=SDL_GL_GetCurrentContext();
        if(!current)return;
        GLint draw=0;
        if(mask & GL_COLOR_BUFFER_BIT) {
            // An offscreen pass may clear its own color after the HUD starts.
            if(ready&&owner==current) {
                glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
                if(!draw)ready=false;
            }
            return;
        }
        if(ready&&owner==current)return;
        GLint vp[4]{},bits=0,read=0,samples=0;
        glGetIntegerv(GL_VIEWPORT,vp);
        if(vp[0]||vp[1]||vp[2]<320||vp[3]<200||vp[2]>3840||vp[3]>2160)return;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
        if(draw)return;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
        glGetIntegerv(GL_DEPTH_BITS,&bits);
        glGetIntegerv(GL_SAMPLES,&samples);
        if(!bits||samples>1)return;
        ready=false;
        w=vp[2];h=vp[3];
        try { values.resize(size_t(w)*h); } catch(...) { return; }
        {
            PixelState pixels(false);
            if(read)ext_glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
            glReadPixels(0,0,w,h,GL_DEPTH_COMPONENT,GL_FLOAT,values.data());
            if(read)ext_glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
        }
        owner=current;
        ready=populated(values);
    }
    const float* consume(int width,int height) {
        if(!ready||owner!=SDL_GL_GetCurrentContext())return nullptr;
        ready=false;
        return w==width&&h==height?values.data():nullptr;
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
    struct ClientState {
        k1scene::PixelState pixels{true};
        GLint readFbo=0,drawFbo=0,binding=0,readBuffer=0;
        ClientState(){
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&readFbo);
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&drawFbo);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding);
            ext_glBindFramebuffer(GL_FRAMEBUFFER,0);
            glGetIntegerv(GL_READ_BUFFER,&readBuffer);
            glReadBuffer(GL_BACK);
        }
        ~ClientState() {
            glBindTexture(GL_TEXTURE_2D,binding);
            ext_glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
            glReadBuffer(readBuffer);
            ext_glBindFramebuffer(GL_READ_FRAMEBUFFER,readFbo);
            ext_glBindFramebuffer(GL_DRAW_FRAMEBUFFER,drawFbo);
        }
    };
    void disable(const char* why,long hr=0,bool badge=false) {
        show=false;
        if(!k1video::fallback(seen))return;
        klog("K1: Direct3D 11 unavailable (%s, %x), retaining Classic",why,(unsigned)hr);
        badgeAt=SDL_GetTicks();show=badge;
    }
    // Return a readable, processed image for the final scale blit. Zero keeps
    // the untouched game back buffer as the source, including on DX failure.
    GLuint prepare(int w,int h) {
        const float* world=k1scene::currentDepth().consume(w,h);
        if(w<320||h<200||w>3840||h>2160)return 0;
        unsigned n=k1video::revision.load();
        if(n!=seen){seen=n;show=true;badgeAt=SDL_GetTicks();frames=0;}
        if(show && Uint32(SDL_GetTicks()-badgeAt)>2000)show=false;
        bool enabled=k1video::enhanced.load();
        if(!enabled&&!show)return 0;
        if(!ext_glBindBuffer||!ext_glBindFramebuffer||!ext_glBlitFramebuffer||
           !ext_glFramebufferTexture2D||!ext_glCheckFramebufferStatus||!ext_glGenFramebuffers) {
            if(enabled)disable("missing GL transport");
            return 0;
        }
        const auto started=SDL_GetPerformanceCounter();
        try {
            rgba.resize(size_t(w)*h*4);
            ClientState state;
            GLint samples=0,bits=0;
            glGetIntegerv(GL_SAMPLES,&samples);
            if(samples>1){ if(enabled)disable("multisampling active");return 0; }
            glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
            if(enabled) {
                glGetIntegerv(GL_DEPTH_BITS,&bits);
                if(bits>0&&!world) {
                    z.resize(size_t(w)*h);
                    glReadPixels(0,0,w,h,GL_DEPTH_COMPONENT,GL_FLOAT,z.data());
                    if(k1scene::populated(z))world=z.data();
                }
                long hr=k1Filter(w,h,rgba.data(),world,1.f);
                if(hr<0){disable("D3D device or transfer",hr,true);enabled=false;}
            }
            if(show)k1video::badge(rgba.data(),w,h,enabled);
            if(!framebuffer)ext_glGenFramebuffers(1,&framebuffer);
            if(!texture)glGenTextures(1,&texture);
            if(!framebuffer||!texture){if(enabled)disable("texture allocation");return 0;}
            glBindTexture(GL_TEXTURE_2D,texture);
            if(w!=width||h!=height) {
                // GL can retain the previous allocation on failure. A complete
                // FBO alone does not prove the requested size was allocated.
                width=height=0;
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
                GLint tw=0,th=0;
                glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&tw);
                glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT,&th);
                if(tw!=w||th!=h){disable("texture resize");return 0;}
                ext_glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);
                ext_glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
                if(ext_glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){
                    disable("unavailable framebuffer");
                    return 0;
                }
                width=w;height=h;
            }
            glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
            ++frames;
            if(enabled&&(frames==1||frames%600==0)){
                auto ms=(SDL_GetPerformanceCounter()-started)*1000/SDL_GetPerformanceFrequency();
                klog("K1 Direct3D 11 pass %ux%u, %u ms, frame %u, depth %u",unsigned(w),unsigned(h),unsigned(ms),frames,unsigned(world!=nullptr));
            }
            return framebuffer;
        } catch(...) {
            // Drawing a badge here would retry the same failed allocation
            // every frame and reset its timeout. Go straight to Classic.
            std::vector<unsigned char>().swap(rgba);
            std::vector<float>().swap(z);
            auto& depth=k1scene::currentDepth();
            depth.ready=false;
            std::vector<float>().swap(depth.values);
            disable("insufficient memory");
            return 0;
        }
    }
};

// One scaler per guest GL context. A processed frame is already offscreen,
// so present it directly. Only Classic scaling needs a second surface to
// avoid overlapping source and destination rectangles on the back buffer.
struct K1Scale {
    K1Effects effects;
    GLuint fbo=0,color=0;
    int width=0,height=0;
    bool allocateClassic(int w,int h) {
        if(!ext_glGenFramebuffers||!ext_glGenRenderbuffers||!ext_glBindRenderbuffer||
           !ext_glRenderbufferStorage||!ext_glGetRenderbufferParameteriv||
           !ext_glFramebufferRenderbuffer||!ext_glCheckFramebufferStatus)
            return false;
        if(!fbo)ext_glGenFramebuffers(1,&fbo);
        if(!color)ext_glGenRenderbuffers(1,&color);
        if(!fbo||!color)return false;
        ext_glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);
        if(w==width&&h==height)return true;
        width=height=0;
        GLint oldRB=0;
        glGetIntegerv(GL_RENDERBUFFER_BINDING,&oldRB);
        ext_glBindRenderbuffer(GL_RENDERBUFFER,color);
        ext_glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,w,h);
        GLint rw=0,rh=0;
        ext_glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_WIDTH,&rw);
        ext_glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_HEIGHT,&rh);
        ext_glBindRenderbuffer(GL_RENDERBUFFER,oldRB);
        if(rw!=w||rh!=h)return false;
        ext_glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,color);
        if(ext_glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)return false;
        width=w;height=h;
        return true;
    }
    void present(SDL_Window* host,int w,int h,int guestW=0,int guestH=0) {
        int dw=0,dh=0;
        SDL_GL_GetDrawableSize(host,&dw,&dh);
        if(w<=0||h<=0||dw<w||dh<h) {
            k1scene::currentDepth().consume(w,h);
            return;
        }
        // The movie-to-credits transition can bind a 640x480 X drawable
        // inside a larger guest surface. Its content is top-left aligned.
        // Respect the guest window without resizing the input or CoreWindow.
        int srcY=0;
        if(guestW==640 && guestH==480 && w>guestW && h>guestH) {
            GLint vp[4]{};
            glGetIntegerv(GL_VIEWPORT,vp);
            if(vp[0]==0 && vp[1]==0 && vp[2]==w && vp[3]==h) {
                k1scene::currentDepth().consume(w,h);
                srcY=h-guestH;
                w=guestW;
                h=guestH;
            }
        }
        GLuint processed=srcY?0:effects.prepare(w,h);
        if(!processed&&dw==w&&dh==h)return;
        if(!ext_glBindFramebuffer||!ext_glBlitFramebuffer)return;
        GLint oldDraw=0,oldRead=0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&oldDraw);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&oldRead);
        if(!processed&&!allocateClassic(w,h)) {
            ext_glBindFramebuffer(GL_DRAW_FRAMEBUFFER,oldDraw);
            return;
        }
        const GLboolean scissor=glIsEnabled(GL_SCISSOR_TEST);
        if(scissor)glDisable(GL_SCISSOR_TEST);
        if(!processed) {
            ext_glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
            GLint read=0;
            glGetIntegerv(GL_READ_BUFFER,&read);
            glReadBuffer(GL_BACK);
            ext_glBlitFramebuffer(0,srcY,w,srcY+h,0,0,w,h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
            glReadBuffer(read);
        }
        ext_glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
        GLint draw=0;
        glGetIntegerv(GL_DRAW_BUFFER,&draw);
        glDrawBuffer(GL_BACK);
        ext_glBindFramebuffer(GL_READ_FRAMEBUFFER,processed?processed:fbo);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        const int outW=dw*h<=dh*w?dw:dh*w/h;
        const int outH=dw*h<=dh*w?dw*h/w:dh;
        const int x=(dw-outW)/2,y=(dh-outH)/2;
        if(outW!=dw||outH!=dh) {
            GLboolean mask[4];
            GLfloat clear[4];
            glGetBooleanv(GL_COLOR_WRITEMASK,mask);
            glGetFloatv(GL_COLOR_CLEAR_VALUE,clear);
            glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
            glClearColor(0,0,0,1);
            glClear(GL_COLOR_BUFFER_BIT);
            glClearColor(clear[0],clear[1],clear[2],clear[3]);
            glColorMask(mask[0],mask[1],mask[2],mask[3]);
        }
        ext_glBlitFramebuffer(0,0,w,h,x,y,x+outW,y+outH,GL_COLOR_BUFFER_BIT,
                             w==outW&&h==outH?GL_NEAREST:GL_LINEAR);
        glDrawBuffer(draw);
        if(scissor)glEnable(GL_SCISSOR_TEST);
        ext_glBindFramebuffer(GL_DRAW_FRAMEBUFFER,oldDraw);
        ext_glBindFramebuffer(GL_READ_FRAMEBUFFER,oldRead);
    }
};
