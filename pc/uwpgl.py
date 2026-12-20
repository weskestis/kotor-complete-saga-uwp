#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Use one CoreWindow for Wine's desktop and guest GL on the pinned UWP host."""
from pathlib import Path
import sys


def once(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError("Unexpected Boxedwine source at " + old[:70])
    return text.replace(old, new)


def section(text, start, after, replacement):
    a = text.index(start)
    b = text.index(after, a + len(start))
    return text[:a] + replacement + text[b:]


def desktop(header, cpp):
    cpp = once(cpp, '#include "knativescreenSDL.h"', '''#include "knativescreenSDL.h"
#include <mutex>
std::mutex k1WindowLock;''')
    header = once(header, "    U32 bitsSize;", """    U32 bitsSize = 0;
    bool pendingUpload = true;""")
    header = once(header, "    void hideMainWindow();", """    void hideMainWindow();
    SDL_Window* hostWindow() const { return window; }
    void noteGlSwap() { lastGlSwap.store(KSystem::getMilliesSinceStart()); }""")
    header = once(header, "    U32 lastUpdateTime = 0;", """    U32 lastUpdateTime = 0;
    std::atomic<U32> lastGlSwap{0};
    bool desktopFrame = true;
    bool desktopReady = false;
    SDL_GLContext desktopContext = nullptr;
    bool mayDrawDesktop() const {
        U32 last = lastGlSwap.load();
        return !last || (static_cast<S32>(lastUpdateTime - last) > 0 &&
                         static_cast<U32>(KSystem::getMilliesSinceStart() - last) > 100);
    }""")
    # WinRT owns the native dimensions. A guest mode switch only changes the
    # logical rendering size and mouse coordinates.
    cpp = section(cpp, "    // If full screen, then we just have to change the scale",
                  "U32 KNativeScreenSDL::screenWidth()", """    if (renderer && cx && cy) {
        DISPATCH_MAIN_THREAD_BLOCK_THIS_BEGIN
            SDL_RenderSetLogicalSize(renderer, cx, cy);
        DISPATCH_MAIN_THREAD_BLOCK_END
    }
}

""")
    cpp = section(cpp, "void KNativeScreenSDL::showWindow(bool show)",
                  "void KNativeScreenSDL::clear()", """void KNativeScreenSDL::showWindow(bool show) {
    showOnDraw = false;
    visible = show;
}

""")
    # The SDL event loop repaints X11 even without dirty windows. Do not let it
    # clear the game's back buffer. Remember dirty textures while GL is active
    # so the next GDI frame (including a movie) can take over. Only bind the
    # renderer for an actual draw. X11 skips present() if there are no clients.
    cpp = once(cpp, "void KNativeScreenSDL::clear() {", """void KNativeScreenSDL::clear() {
    desktopReady = false;
    desktopFrame = mayDrawDesktop();""")
    cpp = section(cpp, "    if (KSystem::videoOption != VIDEO_NO_WINDOW && renderer) {",
                  "void KNativeScreenSDL::putBitsOnWnd(", "}\n\n")
    cpp = once(cpp, "    U32 bpp = 32;", """    if (isDirty) {
        lastUpdateTime = KSystem::getMilliesSinceStart();
        wnd->pendingUpload = true;
    }
    if (!desktopFrame || !renderer) return;
    if (!desktopReady) {
        // A desktop frame starts only on the first mapped X11 client.
        // XServer calls present() after all such clients have drawn.
        k1WindowLock.lock();
        if (desktopContext && SDL_GL_MakeCurrent(window, desktopContext) != 0) {
            k1WindowLock.unlock();
            desktopFrame = false;
            return;
        }
        desktopReady = true;
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_RenderClear(renderer);
    }
    isDirty = wnd->pendingUpload;
    U32 bpp = 32;""")
    cpp = once(cpp, """    if (isDirty) {
        lastUpdateTime = KSystem::getMilliesSinceStart();
    }
""", "")
    cpp = once(cpp, "    if (!wnd->sdlTexture) {", """    if (!wnd->sdlTexture) {
        isDirty = true;""")
    cpp = once(cpp, "            SDL_UpdateTexture(wnd->sdlTexture, nullptr, bits, dstPitch);",
               """            if (wnd->sdlTexture && !SDL_UpdateTexture(wnd->sdlTexture, nullptr, bits, dstPitch))
                wnd->pendingUpload = false;""")
    cpp = once(cpp, "        SDL_Rect dstrect;", """        if (!wnd->sdlTexture) return;
        SDL_Rect dstrect;""")
    # Bink switches to a 640x480 DirectDraw surface while Wine still reports
    # the game's 1024x768 desktop. The wider movies include their own bars.
    copy = "        SDL_RenderCopy(renderer, wnd->sdlTexture, nullptr, &dstrect);"
    cpp = once(cpp, copy, """        if (!dstX && !dstY && width == 640 && height == 480) {
            const int sw = screenWidth(), sh = screenHeight();
            const int w = sw * 3 <= sh * 4 ? sw : sh * 4 / 3;
            const int h = sw * 3 <= sh * 4 ? sw * 3 / 4 : sh;
            SDL_Rect movie = {(sw - w) / 2, (sh - h) / 2, w, h};
            SDL_RenderCopy(renderer, wnd->sdlTexture, nullptr, &movie);
            return;
        }
""" + copy)
    cpp = once(cpp, """void KNativeScreenSDL::present() {
    if (KSystem::videoOption != VIDEO_NO_WINDOW) {""",
               """void KNativeScreenSDL::present() {
    if (desktopReady && mayDrawDesktop()) {""")
    cpp = once(cpp, """        SDL_RenderPresent(renderer);
    }
    presented = true;""", """        SDL_RenderPresent(renderer);
        presented = true;
    }
    if (desktopReady && desktopContext) SDL_GL_MakeCurrent(nullptr, nullptr);
    if (desktopReady) k1WindowLock.unlock();
    desktopReady = false;""")
    cpp = once(cpp, "    return presented;", "    return result;")
    cpp = section(cpp, "void KNativeScreenSDL::hideMainWindow()",
                  "    if (renderer && !cursorTexture)", """void KNativeScreenSDL::hideMainWindow() {
    visible = false;
}

void KNativeScreenSDL::recreateMainWindow() {
    if (KSystem::videoOption == VIDEO_NO_WINDOW || window) return;
    SDL_GL_ResetAttributes();
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengl");
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    input->scaleX = input->scaleY = 100;
    input->scaleXOffset = input->scaleYOffset = 0;
    window = SDL_CreateWindow("KOTOR I PC", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                              input->width, input->height, SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN);
    if (!window) {
        klog("Could not create the UWP OpenGL window: %s", SDL_GetError());
        return;
    }
    int flags = SDL_RENDERER_ACCELERATED;
    if (vsync != VSYNC_DISABLED) flags |= SDL_RENDERER_PRESENTVSYNC;
    renderer = SDL_CreateRenderer(window, -1, flags);
    if (!renderer && (flags & SDL_RENDERER_PRESENTVSYNC))
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
    if (!renderer) {
        klog("Could not create the Wine desktop renderer: %s", SDL_GetError());
        return;
    }
    desktopContext = SDL_GL_GetCurrentContext();
    SDL_RenderSetLogicalSize(renderer, input->width, input->height);
#ifdef BOXEDWINE_UWP
""")
    if not cpp.rstrip().endswith("}"):
        raise RuntimeError("Unexpected SDL desktop footer")
    cpp = cpp.rstrip()[:-1].rstrip() + """
    if (desktopContext) SDL_GL_MakeCurrent(nullptr, nullptr);
}
"""
    cpp = once(cpp, "    destroyTextureCache();", """    if (window && desktopContext) SDL_GL_MakeCurrent(window, desktopContext);
    desktopContext = nullptr;
    destroyTextureCache();""")
    return header, cpp


# Each context owns its scratch surface. Blitting a framebuffer onto itself
# with overlapping source and destination rectangles has undefined results.
SCALE = """#include "../../../pc/k1_bridge.hpp"
struct K1Scale {
    K1Effects effects;
    GLuint fbo = 0;
    GLuint color = 0;
    int width = 0, height = 0;

    void present(SDL_Window* host, int w, int h) {
        int dw = 0, dh = 0;
        SDL_GL_GetDrawableSize(host, &dw, &dh);
        if (w <= 0 || h <= 0 || dw < w || dh < h) return;
        effects.apply(w, h);
        if (dw == w && dh == h) return;
        if (!ext_glBindFramebuffer || !ext_glBlitFramebuffer || !ext_glGenFramebuffers ||
            !ext_glGenRenderbuffers || !ext_glBindRenderbuffer || !ext_glRenderbufferStorage ||
            !ext_glFramebufferRenderbuffer || !ext_glCheckFramebufferStatus) return;
        GLint oldDraw = 0, oldRead = 0, oldRB = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldRead);
        glGetIntegerv(GL_RENDERBUFFER_BINDING, &oldRB);
        if (!fbo) ext_glGenFramebuffers(1, &fbo);
        if (!color) ext_glGenRenderbuffers(1, &color);
        if (!fbo || !color) return;
        ext_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        if (w != width || h != height) {
            ext_glBindRenderbuffer(GL_RENDERBUFFER, color);
            ext_glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
            ext_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
            ext_glBindRenderbuffer(GL_RENDERBUFFER, oldRB);
            if (ext_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                ext_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, oldDraw);
                ext_glBindFramebuffer(GL_READ_FRAMEBUFFER, oldRead);
                return;
            }
            width = w;
            height = h;
        }
        GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
        GLboolean mask[4];
        GLfloat clear[4];
        glGetBooleanv(GL_COLOR_WRITEMASK, mask);
        glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        ext_glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        GLint read = 0, draw = 0;
        glGetIntegerv(GL_READ_BUFFER, &read);
        glReadBuffer(GL_BACK);
        ext_glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glReadBuffer(read);
        ext_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glGetIntegerv(GL_DRAW_BUFFER, &draw);
        glDrawBuffer(GL_BACK);
        ext_glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        const int outW = dw * h <= dh * w ? dw : dh * w / h;
        const int outH = dw * h <= dh * w ? dw * h / w : dh;
        const int x = (dw - outW) / 2;
        const int y = (dh - outH) / 2;
        ext_glBlitFramebuffer(0, 0, w, h, x, y, x + outW, y + outH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glDrawBuffer(draw);
        glClearColor(clear[0], clear[1], clear[2], clear[3]);
        glColorMask(mask[0], mask[1], mask[2], mask[3]);
        if (scissor) glEnable(GL_SCISSOR_TEST);
        ext_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, oldDraw);
        ext_glBindFramebuffer(GL_READ_FRAMEBUFFER, oldRead);
    }
};

"""


def opengl(gl):
    gl = once(gl, '#include "sdlgl.h"', '''#include "sdlgl.h"
#include <mutex>
extern std::mutex k1WindowLock;''')
    gl = section(gl, "static std::atomic_int shownGlWindows;", "class SDLGlWindow :", "")
    # All guest GL drawables borrow the SDL window. Never close or hide it on
    # context changes, temporary pbuffer destruction, or a change of GL format.
    gl = section(gl, "void SDLGlWindow::destroy()", "class SDLGlContext {", """void SDLGlWindow::destroy() {
    window = nullptr;
}

SDLGlWindowPtr SDLGlWindow::createWindow(const std::shared_ptr<GLPixelFormat>& pixelFormat, U32 major, U32 minor, U32 profile, U32 flags, U32 cx, U32 cy) {
    auto* screen = static_cast<KNativeScreenSDL*>(KNativeSystem::getScreen().get());
    if (!pixelFormat || !screen || !screen->hostWindow()) return nullptr;
    return std::make_shared<SDLGlWindow>(screen->hostWindow(), pixelFormat, major, minor, profile, flags);
}

""")
    gl = once(gl, "class SDLGlContext {\npublic:", SCALE + """class SDLGlContext {
public:
    K1Scale scale;""")
    gl = once(gl, """    std::weak_ptr<SDLGlWindow> currentWindow;
    U32 lastUpdateTime = 0;""", """    std::atomic<U32> lastUpdateTime{0};""")
    gl = section(gl, "    shownGlWindows = 0;", "U32 KOpenGLSdl::glCreateContext(", """}

void SDLGlWindow::showWindow(bool show) {
    visible = show;
}

""")
    gl = section(gl, "    SDLGlWindowPtr window;\n    \n",
                 "    U32 result = nextId++;", """    auto window = SDLGlWindow::createWindow(pixelFormat, major, minor, profile, flags, 0, 0);
    if (!window) return 0;

    // WGL binds contexts to threads. Create on the requesting thread, sharing
    // with the requested guest context only, then restore the previous binding.
    // The UI thread keeps its own SDL renderer context for desktop/movie draws.
    BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(contextMutex);
    std::lock_guard<std::mutex> guard(k1WindowLock);
    SDL_GLContext previous = SDL_GL_GetCurrentContext();
    if (sharedContextId) {
        auto shared = contextsById.get(sharedContextId);
        if (!shared || SDL_GL_MakeCurrent(window->window, shared->context) != 0) {
            kwarn("Cannot bind the requested shared GL context: %s", SDL_GetError());
            return 0;
        }
    }
    SDL_GL_ResetAttributes();
    if (major) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
        if (major >= 3) SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, profile);
    }
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, sharedContextId ? 1 : 0);
    SDL_GLContext context = SDL_GL_CreateContext(window->window);
    if (!context) kwarn("Cannot create guest GL context: %s", SDL_GetError());
    if (context) {
        // The default GL viewport is the entire CoreWindow. KOTOR relies
        // on the initial viewport matching the emulated display mode.
        auto screen = KNativeSystem::getScreen();
        glViewport(0, 0, screen->screenWidth(), screen->screenHeight());
        glScissor(0, 0, screen->screenWidth(), screen->screenHeight());
    }
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
    if (SDL_GL_MakeCurrent(window->window, previous) != 0) {
        kwarn("Cannot restore previous GL context: %s", SDL_GetError());
        if (context) SDL_GL_DeleteContext(context);
        return 0;
    }
    if (!context) return 0;
""")
    gl = section(gl, "void KOpenGLSdl::glResizeWindow(", "void KOpenGLSdl::glCreateWindow(", """void KOpenGLSdl::glResizeWindow(const std::shared_ptr<XWindow>& wnd) {
    // CoreWindow dimensions are independent of the guest drawable.
}

void KOpenGLSdl::glSwapBuffers(KThread* thread, const std::shared_ptr<XDrawable>& d) {
    if (!d) return;
    SDLGlWindowPtr window;
    {
        BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(windowMutex);
        window = sdlWindowById.get(d->id);
    }
    if (!window || !window->window || !SDL_GL_GetCurrentContext()) return;
    auto* screen = static_cast<KNativeScreenSDL*>(KNativeSystem::getScreen().get());
    if (!screen) return;
    lastUpdateTime.store(KSystem::getMilliesSinceStart());
    screen->noteGlSwap();
    SDLGlContextPtr current;
    {
        BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(contextMutex);
        current = contextsById.get(thread->currentContext);
    }
    if (current && current->context == SDL_GL_GetCurrentContext())
        current->scale.present(window->window, screen->screenWidth(), screen->screenHeight());
    SDL_GL_SwapWindow(window->window);
}

""")
    gl = section(gl, "    SDLGlWindowPtr window;\n    {\n        BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(windowMutex);\n        window = sdlWindowById.get(wnd->id);",
                 "void KOpenGLSdl::glDestroyWindow(", """    if (!wnd || !cfg) return;
    BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(windowMutex);
    if (!sdlWindowById.get(wnd->id)) {
        auto window = SDLGlWindow::createWindow(cfg->glPixelFormat, 0, 0, 0, 0, wnd->width(), wnd->height());
        if (!window) return;
        window->drawable = wnd;
        sdlWindowById.set(wnd->id, window);
    }
}

""")
    gl = section(gl, "void KOpenGLSdl::warpMouse(", "void SDLGL::iterateFormats(", """void KOpenGLSdl::warpMouse(int x, int y) {
    auto screen = KNativeSystem::getScreen();
    if (screen) screen->warpMouse(x, y);
}

U32 KOpenGLSdl::getLastUpdateTime() {
    return lastUpdateTime.load();
}

void KOpenGLSdl::hideCurrentWindow() {
    // The desktop resumes presenting on its next dirty frame.
}

""")
    gl = once(gl, "        SDL_GL_MakeCurrent(nullptr, 0);\n        return true;",
              "        return SDL_GL_MakeCurrent(nullptr, nullptr) == 0;")
    gl = once(gl, "        SDLGlWindowPtr window;\n\n        {",
              "        if (!d) return false;\n        SDLGlWindowPtr window;\n\n        {")
    gl = once(gl, "                SDL_DestroyWindow(window->window);\n", "")
    gl = once(gl, "            result = SDL_GL_MakeCurrent(window->window, context->context) == 0;",
              """        {
            std::lock_guard<std::mutex> guard(k1WindowLock);
            result = SDL_GL_MakeCurrent(window->window, context->context) == 0;
        }""")
    gl = section(gl, "                KNativeSystem::getCurrentInput()->runOnUiThread([&]() {",
                 "                window->drawable = d;", """                window = SDLGlWindow::createWindow(context->pixelFormat, context->major, context->minor,
                                                   context->profile, context->flags, d->width(), d->height());
                if (!window) return false;
""")
    return gl


def dispatch(cpp):
    cpp = once(cpp, '#include "knativeinputSDL.h"', '''#include "knativeinputSDL.h"
#include <mutex>
extern std::mutex k1WindowLock;''')
    return once(cpp, """    DISPATCH_MAIN_THREAD_BLOCK_THIS_BEGIN
        callback();
    DISPATCH_MAIN_THREAD_BLOCK_END""", """    // Bink keeps the game context bound while DirectDraw flushes to X11.
    // Yield the surface to the synchronous UI draw and restore this thread's
    // context before returning to the guest.
    SDL_GLContext guest = !isMainthread() ? SDL_GL_GetCurrentContext() : nullptr;
    SDL_Window* host = guest ? SDL_GL_GetCurrentWindow() : nullptr;
    bool parked = host && SDL_GL_MakeCurrent(nullptr, nullptr) == 0;
    DISPATCH_MAIN_THREAD_BLOCK_THIS_BEGIN
        callback();
    DISPATCH_MAIN_THREAD_BLOCK_END
    if (parked) {
        std::lock_guard<std::mutex> guard(k1WindowLock);
        if (SDL_GL_MakeCurrent(host, guest) != 0)
            kwarn("Cannot restore guest GL context: %s", SDL_GetError());
    }""")


def patch(root):
    common = root / 'source/opengl/glcommon.cpp'
    c = common.read_text(encoding='utf-8')
    mark = 'static Int99Callback gl_callback[GL_FUNC_COUNT];'
    c = once(c,mark, """void k1BeforeClear(unsigned mask) noexcept;
static void k1CaptureClear(CPU* cpu) {
    k1BeforeClear(ARG1);
    glcommon_glClear(cpu);
}
""" + mark)
    mark = '    gl_callback[kXCreateContext] = gl_common_XCreateContext;'
    c = once(c,mark,'    gl_callback[Clear] = k1CaptureClear;\n'+mark)
    common.write_text(c,encoding='utf-8')
    header = root / 'platform/sdl/knativescreenSDL.h'

    screen = root / 'platform/sdl/knativescreenSDL.cpp'
    graphics = root / 'source/opengl/sdl/sdlgl.cpp'
    events = root / 'platform/sdl/knativeinputSDL.cpp'
    h, c = desktop(header.read_text(encoding='utf-8'), screen.read_text(encoding='utf-8'))
    g = opengl(graphics.read_text(encoding='utf-8'))
    e = dispatch(events.read_text(encoding='utf-8'))
    for path, text in ((header, h), (screen, c), (graphics, g), (events, e)):
        path.write_text(text, encoding='utf-8')


if __name__ == '__main__':
    patch(Path(sys.argv[1]).resolve())
