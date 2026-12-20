#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Apply after controls.py and uwpgl.py to the pinned Boxedwine build."""
from pathlib import Path
import sys


def install(src):
    def edit(relative, old, new, count=1):
        path = src / relative
        src_text = path.read_text(encoding='utf8')
        if src_text.count(old) != count:
            raise ValueError(f"Unexpected Boxedwine source in {relative} at {old[:50]}")
        path.write_text(src_text.replace(old, new), encoding='utf8')

    edit('platform/sdl/knativescreenSDL.cpp', '''    return BString::copy(result);
}

void KNativeScreenSDL::clipboardSetText''', '''    const auto text = BString::copy(result);
    SDL_free(result);
    return text;
}

void KNativeScreenSDL::clipboardSetText''')
    edit('source/opengl/glcommon.cpp', '''        EAX = thread->process->glxStringExtensions;
    }''', '''        EAX = thread->process->glxStringExtensions;
        return;
    }''')
    # Release the XID only. A window may keep a cursor in use after XFreeCursor.
    edit('source/x11/xcursor.h', 'const U32 id;', '''const U32 id;
    KProcessWeakPtr creator;''')
    edit('source/x11/x11common.cpp', '    server->addCursor(cursor);', '''    cursor->creator = cpu->thread->process;
    server->addCursor(cursor);''', 4)
    edit('source/x11/xserver.h', 'XCursorPtr getCursor(U32 id);', '''XCursorPtr getCursor(U32 id);
    int releaseCursor(KThread* thread, U32 id);''')
    edit('source/x11/xserver.cpp', 'void XServer::updateCursor(', '''int XServer::releaseCursor(KThread* thread, U32 id) {
    BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(cursorsMutex);
    const auto cursor = cursors.get(id);
    if (!cursor || cursor->creator.lock() != thread->process) return BadCursor;
    cursors.remove(id);
    return Success;
}

void XServer::updateCursor(''')
    edit('source/x11/x11common.cpp', 'kpanic("x11_FreeCursor");',
         'EAX = XServer::getServer()->releaseCursor(cpu->thread, ARG2);')
    # Serialize the display-owned RandR cache. Its guest arrays are valid
    # until the owning display closes, not until XRRFreeScreenConfigInfo.
    edit('source/x11/displaydata.h', 'XrrData* xrrData = nullptr;', '''XrrData* xrrData = nullptr;
    BOXEDWINE_MUTEX xrrMutex;
    bool xrrClosed = false;
    ~DisplayData();''')
    edit('source/x11/displaydata.cpp', 'void DisplayData::close(KThread* thread) {', '''DisplayData::~DisplayData() {
    delete xrrData;
}

void DisplayData::close(KThread* thread) {
    BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(xrrMutex);
    if (process.lock() != thread->process || xrrClosed) return;
    xrrClosed = true;''')
    edit('source/x11/xserver.cpp', 'U32 vendor = X11_READD(Display, data->displayAddress, vendor);', '''if (data->process.lock() != thread->process ||
        displays.get(data->displayId) != data) return BadValue;
    data->close(thread);
    U32 vendor = X11_READD(Display, data->displayAddress, vendor);''')
    edit('source/x11/xrandr.cpp', '    XrrData* data = displayData->xrrData;', '''    if (!displayData || displayData->process.lock() != thread->process) return 0;
    BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(displayData->xrrMutex);
    if (displayData->xrrClosed) return 0;
    XrrData* data = displayData->xrrData;''', 3)
    edit('source/x11/xrandr.cpp', '''    memory->writed(rateCountAddress, 1);''', '''    if (!data) {
        XrrGetSizes(thread, displayData, screen, 0);
        data = displayData->xrrData;
    }
    memory->writed(rateCountAddress, 1);''')
    edit('source/x11/xrandr.cpp', '''    if (!data->xrrData) {''', '''    if (!data || data->process.lock() != thread->process) return 0;
    BOXEDWINE_CRITICAL_SECTION_WITH_MUTEX(data->xrrMutex);
    if (data->xrrClosed) return 0;
    if (!data->xrrData) {''')


if __name__ == '__main__':
    install(Path(sys.argv[1]))
