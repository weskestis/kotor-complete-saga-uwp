#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Apply PC KOTOR controls to worleydl/Boxedwine-uwp, revision 5514667573e8."""
import shutil
import sys
from pathlib import Path


def replace(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError("Boxedwine source mismatch at " + old[:60])
    return text.replace(old, new)


def section(text, first, after, new):
    start = text.index(first)
    end = text.index(after, start + len(first))
    return text[:start] + new + text[end:]


def patch_x11(root):
    window = root / "source/x11/xwindow.cpp"
    common = root / "source/x11/x11common.cpp"
    w = window.read_text(encoding="utf-8")
    x = common.read_text(encoding="utf-8")
    w = replace(w, '#include "knativesystem.h"',
                '#include "knativesystem.h"\n#include "../../platform/sdl/controls.hpp"')
    # The pinned X11 backend copies events to a queue. It used to fix up
    # the pre-click button mask only after queuing a copy of the old mask.
    a = w.index("void XWindow::buttonNotify(")
    b = w.index("bool XWindow::mouseButtonScreenCoords(", a)
    click = replace(w[a:b], "\tdata->putEvent(event);\n", "")
    click = replace(click, "\tif (XServer::getServer()->trace) {",
                    "\tdata->putEvent(event);\n\tif (XServer::getServer()->trace) {")
    w = w[:a] + click + w[b:]
    w = replace(w, "\traw.valuators.maskAddress = x;\n\traw.valuators.valuesAddress = y;",
                """\tconst auto* delta = k1pad::Motion::current();
\traw.valuators.maskAddress = delta ? delta->x : x;
\traw.valuators.valuesAddress = delta ? delta->y : y;""")
    # xcookie.cookie carries the XY bitmask at byte 24. Byte 24 in the
    # adjacent XIRawEvent instead contains its timestamp. Both button axes
    # use the same pointer values for raw and accelerated movement here.
    x = replace(x, "valuators.maskAddress, rawAddress + 24);",
                "valuators.maskAddress, cookieAddress + 24);")
    values = "X11_WRITED(XIRawEvent, rawAddress, valuators.valuesAddress, values);"
    x = replace(x, values, values + "\n        X11_WRITED(XIRawEvent, rawAddress, raw_values, values);")
    window.write_text(w, encoding="utf-8")
    common.write_text(x, encoding="utf-8")


def patch(root):
    fs = root / "source/io/fsfilenode.cpp"
    f = fs.read_text(encoding="utf-8")
    marker = "    return new FsFileOpenNode(std::dynamic_pointer_cast<FsFileNode>(shared_from_this()), flags, f);"
    f = replace(f, marker, "    k1pad::areaOpened(this->path.c_str());\n" + marker)
    fs.write_text('#include "../../pc/k1_turret.hpp"\n' + f, encoding="utf-8")
    sdl = root / "platform/sdl"
    header = sdl / "knativeinputSDL.h"
    source = sdl / "knativeinputSDL.cpp"
    screen = sdl / "knativescreenSDL.cpp"
    loop = root / "source/sdl/multiThreaded/threadedMainloop.cpp"
    h, c, v, m = [p.read_text(encoding="utf-8") for p in (header, source, screen, loop)]
    if '#include "controls.hpp"' in h:
        raise RuntimeError("Apply KOTOR controls to a clean checkout")
    c = '#include "../../pc/k1_turret.hpp"\n#include "../../pc/k1_visual.hpp"\n' + c
    h = section(h, "typedef enum", "class KNativeInputSDL", '#include "controls.hpp"\n\n')
    h = section(h, "    float virtualMouseDX", "    U32 width", "    k1pad::Pad pad;\n\n")
    h = section(h, "    // maybe patch libuwp", "    bool handlSdlEvent", "")
    c = section(c, "static std::bitset<AxisStateType", "KNativeInputSDL::KNativeInputSDL(", """
static_assert(SDL_CONTROLLER_BUTTON_A == int(k1pad::A) &&
              SDL_CONTROLLER_BUTTON_DPAD_RIGHT == int(k1pad::Right) &&
              SDL_CONTROLLER_AXIS_TRIGGERRIGHT == int(k1pad::RTrigger) &&
              SDL_SCANCODE_W == int(k1pad::KeyW) && SDL_SCANCODE_F4 == int(k1pad::F4),
              "Expected SDL2 controller and keyboard constants");

""")
    c = replace(c, "    uwp_GetScreenSize(&this->fullWidth, &this->fullHeight);",
                "    pad.warp(cx/2, cy/2, cx, cy);")
    c = replace(c, "    width = cx;\n    height = cy;",
                "    width = cx;\n    height = cy;\n    pad.warp(cx/2, cy/2, cx, cy);")
    c = section(c, "    const bool changed = virtualMouseDX", "bool KNativeInputSDL::getMousePos", """
    return pad.tick(SDL_GetTicks(), width, height, *x, *y);
}

""")
    c = section(c, "#ifndef BOXEDWINE_UWP\n    unsigned int result = SDL_GetMouseState(x, y);",
                "void KNativeInputSDL::setMousePos", """
    pad.point(*x, *y);
    return true;
}

""")
    c = replace(c, """    x = xToScreen(x);
    y = yToScreen(y);

    KNativeSystem::warpMouse(x, y);""", """    pad.warp(x, y, width, height);
#ifndef BOXEDWINE_UWP
    KNativeSystem::warpMouse(xToScreen(x), yToScreen(y));
#endif""")
    c = replace(c, "        y = (int)height;", "        y = (int)height-1;")
    c = replace(c, "if (mods & KMOD_ALT) {\n        modifiers |= NATIVE_CONTROL_MASK;",
                "if (mods & KMOD_ALT) {\n        modifiers |= NATIVE_ALT_MASK;")
    c = replace(c, "    U32 modifiers = 0;", """    U32 modifiers = 0;
    const unsigned pressed = pad.buttons.load();
    if (pressed & 1) modifiers |= NATIVE_LEFT_BUTTON_MASK;
    if (pressed & 2) modifiers |= NATIVE_RIGHT_BUTTON_MASK;""")
    c = replace(c, "    if (SDL_WaitEventTimeout(&e, ms) == 1) {", """    tickVirtualMouse();
    if (SDL_WaitEventTimeout(&e, ms > 8 ? 8 : ms) == 1) {""")
    c = section(c, "void KNativeInputSDL::refreshControllers()", "#ifndef SDLK_NUMLOCK", """
void KNativeInputSDL::refreshControllers() {
    // Closing a live controller discards its held state. SDL may then omit
    // the release when another gamepad is plugged in during a drag or walk.
    for (auto& padHandle : _gameControllers) {
        if (padHandle && !SDL_GameControllerGetAttached(padHandle)) {
            SDL_GameControllerClose(padHandle);
            padHandle = nullptr;
        }
    }
    const int connected = SDL_NumJoysticks();
    for (int i = 0; i < connected; ++i) {
        const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        if (id < 0 || !SDL_IsGameController(i) || SDL_GameControllerFromInstanceID(id)) continue;
        for (auto& padHandle : _gameControllers) {
            if (!padHandle) {
                padHandle = SDL_GameControllerOpen(i);
                break;
            }
        }
    }
}

""")
    c = replace(c, "bool KNativeInputSDL::handlSdlEvent(SDL_Event* e) {", """
bool KNativeInputSDL::handlSdlEvent(SDL_Event* e) {
    auto emit = [this](k1pad::Action action, bool down) {
        if (action == k1pad::ToggleGraphics) {
            if (down) k1video::toggle();
            return;
        }
        // Use guest coordinates directly. Rounding through a fractional
        // host display transform would move clicks away from menu items.
        if (action < k1pad::Primary) {
            key(static_cast<U32>(action), 0, down ? 1u : 0u);
            return;
        }
        XServer* server = XServer::getServer(true);
        if (!server) return;
        int px, py;
        pad.point(px, py);
        if (action == k1pad::Primary || action == k1pad::Secondary) {
            server->mouseButton(action == k1pad::Primary ? 1u : 3u, px, py, down);
        } else if (down) {
            const unsigned b = action == k1pad::WheelUp ? 4u : 5u;
            server->mouseButton(b, px, py, true);
            server->mouseButton(b, px, py, false);
        }
    };
    pad.turretMode(k1pad::inTurret.load(std::memory_order_relaxed), emit);
    if (e->type == SDL_APP_WILLENTERBACKGROUND || e->type == SDL_APP_DIDENTERBACKGROUND) {
        pad.background = true;
        pad.focus(false, emit);
    } else if (e->type == SDL_APP_DIDENTERFOREGROUND) {
        pad.background = false;
        pad.focus(true, emit);
    } else if (e->type == SDL_QUIT ||
               (e->type == SDL_WINDOWEVENT && e->window.event == SDL_WINDOWEVENT_FOCUS_LOST)) {
        pad.focus(false, emit);
    } else if (e->type == SDL_WINDOWEVENT && (e->window.event == SDL_WINDOWEVENT_FOCUS_GAINED ||
                                               e->window.event == SDL_WINDOWEVENT_SHOWN)) {
        pad.focus(true, emit);
    }
    if ((e->type == SDL_KEYDOWN || e->type == SDL_KEYUP) &&
        !pad.keyboard(e->key.keysym.scancode, e->type == SDL_KEYDOWN, e->key.repeat != 0)) return true;
""")
    c = replace(c, "        BOXEDWINE_RECORDER_HANDLE_MOUSE_MOVE(e->motion.x, e->motion.y);",
                """        k1pad::Motion physical(e->motion.xrel, e->motion.yrel);
        pad.warp(xFromScreen(e->motion.x), yFromScreen(e->motion.y), width, height);
        BOXEDWINE_RECORDER_HANDLE_MOUSE_MOVE(e->motion.x, e->motion.y);""")
    c = c[:c.index("    // Basic gamepad mapping")] + """
    } else if (e->type == SDL_CONTROLLERDEVICEADDED || e->type == SDL_CONTROLLERDEVICEREMOVED ||
               e->type == SDL_CONTROLLERDEVICEREMAPPED) {
        // Only ADDED uses the current device index. The other events carry
        // the stable instance ID that owns the buttons and axes.
        if (e->type != SDL_CONTROLLERDEVICEADDED) pad.deviceChanged(e->cdevice.which, emit);
        refreshControllers();
    } else if (e->type == SDL_CONTROLLERBUTTONDOWN || e->type == SDL_CONTROLLERBUTTONUP) {
        pad.controllerButton(e->cbutton.which, e->cbutton.button, e->type == SDL_CONTROLLERBUTTONDOWN, emit);
    } else if (e->type == SDL_CONTROLLERAXISMOTION) {
        pad.controllerAxis(e->caxis.which, e->caxis.axis, e->caxis.value, emit);
    }
    return true;
}

void KNativeInputSDL::tickVirtualMouse() {
    // A module load can finish before another controller event arrives.
    // Flush held directions on the SDL thread even if the player is idle.
    pad.turretMode(k1pad::inTurret.load(std::memory_order_relaxed),
        [this](k1pad::Action action, bool down) {
            key(static_cast<U32>(action), 0, down ? 1u : 0u);
        });
    int dx, dy;
    if (!getVirtualMouseDelta(&dx, &dy)) return;
    XServer* server = XServer::getServer(true);
    if (!server) return;
    int px, py;
    pad.point(px, py);
    k1pad::Motion movement(dx, dy);
    server->mouseMove(px, py, false);
}
"""
    # Input changes belong to the SDL loop. It previously used a second thread
    # that raced SDL events and could survive the window on early shutdown.
    m = section(m, "// Tick mouse on separate thread", "    isMainThread = true;",
                "bool doMainLoop() {\n")
    m = replace(m, "    mouseTicker.join();", "")
    # Xbox has no system cursor. Only draw on the SDL desktop. In GL the
    # original game handles its own pointer when EnableHardwareMouse is off.
    # Direct launch never initializes the optional ImGui launcher. Its cleanup
    # assumes a live GL context and is unsafe on this path.
    v = v.replace("        resetContext(); // DLW: Still seem to need this or get stuck in infinite loop/mem leak", "")
    v = section(v, "    SDL_Rect cursorrect;", "#endif", """
    if (renderer && this->cursorTexture) {
        int mouseX, mouseY;
        input->getMousePos(&mouseX, &mouseY);
        SDL_Rect cursorrect = {input->xToScreen(mouseX), input->yToScreen(mouseY),
                               this->cursorWidth, this->cursorHeight};
        SDL_RenderCopy(renderer, this->cursorTexture, nullptr, &cursorrect);
    }
""")
    v = section(v, "    // UWP needs to render it's own cursor", "#endif", """
    if (renderer && !cursorTexture) {
        // Draw a high contrast arrow even if the process has a different CWD.
        unsigned int pixels[28][20] = {};
        for (unsigned y=0; y<22; ++y) {
            const unsigned extent = y<17 ? y : 16-(y-16)*2;
            for (unsigned x=0; x<=extent; ++x)
                pixels[y][x]=(x<2 || x+2>extent || y>19) ? 0xff101010u : 0xffffffffu;
        }
        cursorWidth=20;
        cursorHeight=28;
        cursorTexture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STATIC,
                                         cursorWidth,cursorHeight);
        if (cursorTexture) {
            SDL_UpdateTexture(cursorTexture,nullptr,pixels,sizeof(pixels[0]));
            SDL_SetTextureBlendMode(cursorTexture,SDL_BLENDMODE_BLEND);
        }
    }
""")
    v = section(v, "void KNativeScreenSDL::destroyMainWindow() {",
                "void KNativeScreenSDL::hideMainWindow()", """void KNativeScreenSDL::destroyMainWindow() {
    destroyTextureCache();
#ifdef BOXEDWINE_UWP
    if (cursorTexture) SDL_DestroyTexture(cursorTexture);
    cursorTexture=nullptr;
#endif
    if (renderer) SDL_DestroyRenderer(renderer);
    renderer=nullptr;
    if (window) SDL_DestroyWindow(window);
    window=nullptr;
}

""")
    patch_x11(root)
    shutil.copyfile(Path(__file__).resolve().with_name("controls.hpp"), sdl / "controls.hpp")
    for path, data in ((header,h), (source,c), (screen,v), (loop,m)):
        path.write_text(data, encoding="utf-8")


if __name__ == "__main__":
    patch(Path(sys.argv[1]).resolve())
