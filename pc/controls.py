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


def corrected_window(source: str) -> str:
    # XMoveResizeWindow moves the window even when its size is unchanged.
    source=replace(source,
        '\tif (width != this->width() || height != this->height()) {\n\t\tsetSize(width, height);',
        '\tthis->left = x;\n\tthis->top = y;\n\tif (width != this->width() || height != this->height()) {\n\t\tsetSize(width, height);')
    # Subscribers to StructureNotifyMask only monitor the parent itself.
    source=replace(source,
        'iterateEventMask(parent->id, StructureNotifyMask, [this, above]',
        'iterateEventMask(parent->id, SubstructureNotifyMask, [this, above]')
    # Missing event. The parent copy above goes to a separate subscription.
    source=replace(source,
        'event.xreparent.override_redirect = this->attributes.override_redirect;\n\n\t\tif (XServer::getServer()->trace) {',
        'event.xreparent.override_redirect = this->attributes.override_redirect;\n\t\tdata->putEvent(event);\n\n\t\tif (XServer::getServer()->trace) {')
    return source


def corrected_unmap(source: str) -> str:
    first = source.index("int XWindow::unmapWindow() {")
    last = source.index("int XWindow::reparentWindow(", first)
    unmap = source[first:last]
    flags = "event.xmap.override_redirect = this->attributes.override_redirect;"
    expose = "exposeNofity(data, 0, 0, parent->width(), parent->height(), 0);"
    if unmap.count(flags) != 2 or unmap.count(expose) != 1:
        raise RuntimeError("Unexpected guest window unmap implementation")
    # Explicit unmaps, including reparenting, never originate from gravity.
    unmap = unmap.replace(flags, "event.xunmap.from_configure = False;")
    unmap = unmap.replace("event.xmap.", "event.xunmap.")
    unmap = unmap.replace(expose, "parent->" + expose)
    return source[:first] + unmap + source[last:]



def corrected_focus_unmap(source: str) -> str:
    marker = "\tint result = window->unmapWindow();"
    if source.count(marker) != 1:
        raise RuntimeError("Unexpected guest server unmap implementation")
    return source.replace(marker, """    if (window->mapped()) {
        // A disappearing movie must not keep receiving input while the next
        // window maps. Serialize against a newer focus request in the same
        // registry -> keyboard order as setInputFocus. Both locks recurse.
        BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(windowsMutex);
        {
            BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(keyboardMutex);
            for (auto w = inputFocus; w; w = w->getParent()) {
                if (w != window) continue;
                // X11 RevertToNone=0, RevertToPointerRoot=1, RevertToParent=2.
                const U32 revert = static_cast<U32>(keyboardFocus() >> 32);
                U32 fallback = revert == PointerRoot ? PointerRoot : None;
                auto parent = window->getParent();
                if (revert == 2 && parent && parent->isThisAndAncestorsMapped())
                    fallback = parent->id;
                setInputFocus({}, fallback, 0, 0);
                break;
            }
        }
    }
""" + marker)



def ordered_grab(header, source):
    """Apply after patch_focus. Do not take grabbedMutex with windowsMutex held."""
    def change(text, old, new):
        if text.count(old)!=1:
            raise RuntimeError("Unexpected X11 code at " + old[:65])
        return text.replace(old,new)
    header=change(header, 'U32 ungrabPointer(U32 time);',
        'U32 ungrabPointer(U32 time, U32 matchWindow = 0, U32 matchDisplay = 0);')
    # The dispatch thread takes grabbedMutex before the registry mutex.
    # Drop the registry lock before ungrabbing, then check the exact ID
    # *inside* grabbedMutex in case another target has already taken over.
    first=source.index('int XServer::destroyWindow(')
    begin=source.index('\tBOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(windowsMutex);',first)
    end=source.index('\tif (w->id == grabbedId)',begin)
    body=source[begin:end]
    source=change(source,body+'''\tif (w->id == grabbedId) {
\t\tungrabPointer(0);
\t}''','''    {
'''+''.join('    '+l for l in body.splitlines(keepends=True))+'''    }
    ungrabPointer(0, window);''')
    source=change(source,'''\tif (grabbedDisplayId == data->displayId) {
\t\tBOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(this->grabbedMutex);
\t\tungrabPointer(0);
\t}''','    ungrabPointer(0, 0, data->displayId);')
    source=change(source,'''\tif (grabbedId == window->id) {
\t\tungrabPointer(0);
\t}''','    ungrabPointer(0, window->id);')
    for method,mask,notify in (
            ("mouseMove","PointerMotionMask","motionNotify(grabbedDisplay, x, y)"),
            ("mouseButton","pressed ? ButtonPressMask : ButtonReleaseMask",
             "buttonNotify(grabbedDisplay, button, x, y, pressed)")):
        start=source.index("\tif (isGrabbed) {", source.index("void XServer::"+method+"("))
        end=source.index("\tif (root) {",start)
        source=source[:start]+"""    U32 expired = 0;
    {
        BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(grabbedMutex);
        if (isGrabbed) {
            auto grabbed = getWindow(grabbedId);
            auto grabbedDisplay = getDisplayDataById(grabbedDisplayId);
            if (grabbed && grabbedDisplay) {
                if (grabbedMask & ("""+mask+"""))
                    grabbed->"""+notify+""";
                return;
            }
            expired = grabbedId;
        }
    }
    if (expired) {
        // Never send an in-flight click for a deleted grab to another window.
        ungrabPointer(0, expired);
        return;
    }
"""+source[end:]
    source=change(source, "setCursor(pointerWindow->getCursor());\n\t}\n\treturn GrabSuccess;\n}\n\n// https:",
        "setCursor(grabbed->getCursor());\n\t}\n\treturn GrabSuccess;\n}\n\n// https:")
    start=source.index("U32 XServer::ungrabPointer(")
    end=source.index("U32 XServer::createColorMap(",start)
    source=source[:start]+"""U32 XServer::ungrabPointer(U32 time, U32 matchWindow, U32 matchDisplay) {
    U32 previous;
    {
        BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(grabbedMutex);
        if (!grabbedId || (matchWindow && matchWindow != grabbedId) ||
            (matchDisplay && matchDisplay != grabbedDisplayId)) return GrabSuccess;
        previous = grabbedId;
        grabbedId = grabbedDisplayId = grabbedConfinedId = 0;
        grabbedMask = 0;
        isGrabbed = false;
    }
    auto prev = getWindow(previous);
    S32 x = 0, y = 0;
    KNativeSystem::getCurrentInput()->getMousePos(&x, &y);
    auto target = root->getWindowFromPoint(x, y);
    {
        BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(grabbedMutex);
        if (isGrabbed) return GrabSuccess;
        pointerWindow = target;
        if (target && prev)
            pointerMoved(prev, target, x, y, NotifyUngrab);
    }
    // A synchronous SDL cursor request must run outside both locks.
    if (target && prev) KNativeSystem::getScreen()->setCursor(target->getCursor());
    return GrabSuccess;
}

"""+source[end:]
    return header,source



def atomic_pointer_window(source: str) -> str:
    """Publish each hover target before delivering crossing events.

    XServer::pointerMoved takes shared pointers by const reference. A caller
    must pass a stable previous value, not a reference to the shared member
    that another window or SDL event can replace during notification.
    """
    def change(old, new, count=1):
        nonlocal source
        if source.count(old) != count:
            raise RuntimeError("Unexpected X11 pointer handling at " + old[:65])
        source = source.replace(old, new)

    # Free atomic shared_ptr functions also work in the C++17 UWP build.
    change("pointerWindow = root;", "std::atomic_store(&pointerWindow, root);")
    change("if (pointerWindow == wnd)", "if (std::atomic_load(&pointerWindow) == wnd)")
    change("""if (wnd != server->pointerWindow) {
\t\t\t\tserver->pointerMoved(server->pointerWindow, wnd, x, y, NotifyNormal);
\t\t\t\tserver->pointerWindow = wnd;
\t\t\t}""", """auto previous = std::atomic_exchange(&server->pointerWindow, wnd);
\t\t\tif (previous && previous != wnd)
\t\t\t\tserver->pointerMoved(previous, wnd, x, y, NotifyNormal);""", 2)
    change("""if (wnd != pointerWindow) {
\t\t\t\tpointerMoved(pointerWindow, wnd, x, y, NotifyNormal);
\t\t\t\tpointerWindow = wnd;
\t\t\t\tKNativeSystem::getScreen()->setCursor(wnd->getCursor());
\t\t\t}""", """auto previous = std::atomic_exchange(&pointerWindow, wnd);
\t\t\tif (previous != wnd) {
\t\t\t\tif (previous) pointerMoved(previous, wnd, x, y, NotifyNormal);
\t\t\t\tif (std::atomic_load(&pointerWindow) == wnd)
\t\t\t\t\tKNativeSystem::getScreen()->setCursor(wnd->getCursor());
\t\t\t}""")
    change("if (pointerWindow->id != grabbed->id) {", """auto previous = std::atomic_exchange(&pointerWindow, grabbed);
\t\tif (previous != grabbed) {""")
    change("pointerMoved(pointerWindow, grabbed, x, y, NotifyGrab);\n\t\t\tpointerWindow = grabbed;",
           "if (previous) pointerMoved(previous, grabbed, x, y, NotifyGrab);")
    change("if (updateCursor) {", "if (updateCursor && std::atomic_load(&pointerWindow) == grabbed) {")
    change("pointerWindow = target;", "std::atomic_store(&pointerWindow, target);")
    change("if (target && prev) KNativeSystem::getScreen()->setCursor(target->getCursor());",
           "if (target && prev && std::atomic_load(&pointerWindow) == target)\n        KNativeSystem::getScreen()->setCursor(target->getCursor());")
    if any('pointerWindow' in line and 'std::atomic_' not in line for line in source.splitlines()):
        raise RuntimeError("Unexpected non-atomic pointer window access")
    return source


def patch_focus(root):
    x11 = root / "source/x11"
    paths = [x11 / name for name in ("xserver.h", "xserver.cpp", "x11common.cpp", "xwindow.cpp")]
    h, s, x, w = [path.read_text(encoding="utf-8") for path in paths]
    for name in ("grabbedId", "grabbedConfinedId", "grabbedDisplayId", "grabbedMask", "grabbedTime"):
        h = replace(h, f"U32 {name};", f"U32 {name} = 0;")
    s = replace(s, """if (confined) {
\t\t\tthis->grabbedConfinedId = confined->id;
\t\t}""", "this->grabbedConfinedId = confined ? confined->id : 0;")
    # The guest may replace the current keyboard window while SDL dispatches
    # an axis event. Only dispatch touches the pointer. Readers take the ID
    # and the revert mode as one snapshot without acquiring the event lock.
    h = replace(h, """\tXWindowPtr inputFocus;
\tU32 inputFocusRevertTo = 0;""",
                """\tU64 keyboardFocus() const { return focusSnapshot.load(); }

private:
\tXWindowPtr inputFocus;
\tstd::atomic<U64> focusSnapshot{0};

public:""")
    mark = "\tvoid pointerMovedParentToChild("
    h = replace(h, mark, """\tBOXEDWINE_MUTEX keyboardMutex;
\tU32 heldDirections[4]{};
\tvoid sendDirections(bool down);

""" + mark)
    s = section(s, "U32 XServer::setInputFocus(", "const XWindowPtr& XServer::getRoot()", """
void XServer::sendDirections(bool down) {
    // Only transfer continuous movement across guest window changes.
    // Never replay a pause, party switch, click or save/load shortcut.
    for (U32 code : heldDirections) {
        if (!code) continue;
        S32 x = 0, y = 0;
        KNativeSystem::getCurrentInput()->getMousePos(&x, &y);
        inputFocus->keyScreenCoords(code, x, y, down);
    }
}

U32 XServer::setInputFocus(const DisplayDataPtr& data, U32 window, U32 revertTo, U32 time, bool trace) {
    // Serialize lookup and assignment with destroyWindow. Do not hold the
    // registry lock while enqueueing focus or key events during a switch.
#ifdef BOXEDWINE_MULTI_THREADED
    std::unique_lock<BOXEDWINE_MUTEX> registry(windowsMutex);
#endif
    XWindowPtr target;
    if (window != None && window != PointerRoot) {
        target = getWindow(window);
        if (!target) return BadWindow;
    }
    BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(keyboardMutex);
#ifdef BOXEDWINE_MULTI_THREADED
    registry.unlock();
#endif
    if (data && target && !k1intro::startup.presented.load() &&
        target->width()==640 && target->height()==480 &&
        k1intro::startup.covered(window, inputFocus ? inputFocus->id : 0,
            inputFocus && inputFocus != root && inputFocus->mapped() &&
            inputFocus->width()==640 && inputFocus->height()==480)) return Success;
    if (trace && this->trace && data) {
        BString log;
        log.append(data->displayId, 16);
        log += " SetInputFocus revert-to=";
        log.append(revertTo, 16);
        log += " focus=";
        log.append(window, 16);
        klog(log.c_str());
    }
    if (inputFocus != target && inputFocus) {
        sendDirections(false);
        inputFocus->focusOut();
    }
    focusSnapshot.store((static_cast<U64>(revertTo) << 32) | window);
    if (inputFocus != target) {
        inputFocus = target;
        if (inputFocus) {
            inputFocus->focusIn();
            sendDirections(true);
        }
    }
    return Success;
}

""")
    s = replace(s, "\tw->onDestroy();", """\tif (static_cast<U32>(keyboardFocus()) == window) setInputFocus({}, None, 0, 0);
\tw->onDestroy();""")
    s = replace(s, "void XServer::key(U32 key, bool pressed) {",
                """void XServer::key(U32 key, bool pressed) {
    BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(keyboardMutex);
    const U32 code = pressed ? key : 0;
    switch (XKeyboard::keycodeToKeysym(key, 0)) {
    case XK_w: heldDirections[0] = code; break;
    case XK_a: heldDirections[1] = code; break;
    case XK_s: heldDirections[2] = code; break;
    case XK_d: heldDirections[3] = code; break;
    }""")
    x = replace(x, "if (focus != PointerRoot) {", "if (focus != PointerRoot && focus != None) {")
    x = replace(x, "    memory->writed(ARG2, server->inputFocus->id);",
                """    const U64 focus = server->keyboardFocus();
    memory->writed(ARG2, static_cast<U32>(focus));""")
    x = replace(x, "    memory->writed(ARG3, server->inputFocusRevertTo);",
                "    memory->writed(ARG3, static_cast<U32>(focus >> 32));")
    x = replace(x, "log.append(server->inputFocusRevertTo, 16);",
                "log.append(static_cast<U32>(focus >> 32), 16);")
    x = replace(x, "log.append(server->inputFocus->id, 16);",
                "log.append(static_cast<U32>(focus), 16);")
    w = replace(w, "XWindowPtr focus = XServer::getServer()->inputFocus;",
                "const U32 focus = static_cast<U32>(XServer::getServer()->keyboardFocus());")
    w = replace(w, "if (w->id == focus->id)", "if (w->id == focus)")
    s = '#include "../../pc/k1_startup.hpp"\n' + corrected_focus_unmap(s)
    h, s = ordered_grab(h, s)
    s = atomic_pointer_window(s)
    s = replace(s, "delete value;", "delete[] value;")
    for path, source in zip(paths, (h, s, x, w)):
        path.write_text(source, encoding="utf-8")




def corrected_pointer_queries(source):
    # Both Xlib calls return Bool. This host has one screen, so returning
    # Success (zero) would tell Wine to ignore a successful query.
    def fix(signature, before, after):
        nonlocal source
        a = source.index("static void x11_" + signature + "(CPU* cpu) {")
        b = source.index("\n}", a)
        block = replace(source[a:b], "EAX = BadWindow;", "EAX = False;")
        block = replace(block, "EAX = Success;", "EAX = True;")
        source = source[:a] + replace(block, before, after) + source[b:]

    # XQueryPointer reports the immediate child containing the pointer,
    # or None if its visible target is outside this branch or the window itself.
    fix("QueryPointer", """    XWindowPtr child = root->getWindowFromPoint(x, y);
    memory->writed(ARG4, child->id);""", """    U32 child = None;
    for (auto hit = root->getWindowFromPoint(x, y); hit && hit != window;) {
        auto parent = hit->getParent();
        if (parent == window) {
            child = hit->id;
            break;
        }
        hit = parent;
    }
    memory->writed(ARG4, child);""")

    # XTranslateCoordinates considers mapped children of the destination,
    # independent of any unrelated window covering the point on screen.
    fix("TranslateCoordinates", """    XWindowPtr w = server->getRoot()->getWindowFromPoint(x, y);
    dest_w->screenToWindow(x, y);
    memory->writed(ARG6, x);
    memory->writed(ARG7, y);
    memory->writed(ARG8, w ? w->id : 0);""", """    U32 child = None;
    dest_w->iterateMappedChildrenFrontToBack([&](const XWindowPtr& w) {
        S32 wx = x, wy = y;
        w->screenToWindow(wx, wy);
        if (wx < 0 || wy < 0 || static_cast<U32>(wx) >= w->width() ||
            static_cast<U32>(wy) >= w->height()) return true;
        child = w->id;
        return false;
    });
    dest_w->screenToWindow(x, y);
    memory->writed(ARG6, x);
    memory->writed(ARG7, y);
    memory->writed(ARG8, child);""")
    return source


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
    window.write_text(corrected_unmap(corrected_window(w)), encoding="utf-8")
    common.write_text(corrected_pointer_queries(x), encoding="utf-8")


def patch(root):
    fs = root / "source/io/fsfilenode.cpp"
    f = fs.read_text(encoding="utf-8")
    marker = "    return new FsFileOpenNode(std::dynamic_pointer_cast<FsFileNode>(shared_from_this()), flags, f);"
    f = replace(f, marker, "    k1intro::startup.opened(this->path.c_str());\n    k1pad::areaOpened(this->path.c_str());\n" + marker)
    fs.write_text('#include "../../pc/k1_startup.hpp"\n#include "../../pc/k1_turret.hpp"\n' + f, encoding="utf-8")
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
        if (e->type != SDL_CONTROLLERDEVICEADDED)
            pad.deviceChanged(e->cdevice.which, emit, e->type == SDL_CONTROLLERDEVICEREMAPPED);
        refreshControllers();
    } else if (e->type == SDL_CONTROLLERBUTTONDOWN || e->type == SDL_CONTROLLERBUTTONUP) {
        pad.controllerButton(e->cbutton.which, e->cbutton.button, e->type == SDL_CONTROLLERBUTTONDOWN, emit);
    } else if (e->type == SDL_CONTROLLERAXISMOTION) {
        pad.controllerAxis(e->caxis.which, e->caxis.axis, e->caxis.value, emit);
    }
    pad.resumeMovement([](int id, int& x, int& y) {
        SDL_GameController* handle = SDL_GameControllerFromInstanceID(id);
        if (!handle || !SDL_GameControllerGetAttached(handle)) return false;
        x=SDL_GameControllerGetAxis(handle,SDL_CONTROLLER_AXIS_LEFTX);
        y=SDL_GameControllerGetAxis(handle,SDL_CONTROLLER_AXIS_LEFTY);
        return true;
    },emit);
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
    patch_focus(root)
    shutil.copyfile(Path(__file__).resolve().with_name("controls.hpp"), sdl / "controls.hpp")
    for path, data in ((header,h), (source,c), (screen,v), (loop,m)):
        path.write_text(data, encoding="utf-8")


if __name__ == "__main__":
    patch(Path(sys.argv[1]).resolve())
