# SPDX-License-Identifier: GPL-2.0-or-later
"""Remove the separate Win32 desktop setup from the UWP SDL host."""
from pathlib import Path
import sys


def replace(s, old, new):
    if s.count(old) != 1:
        raise ValueError(f"Unexpected Boxedwine source near {old[:48]}")
    return s.replace(old, new)


def function(src, head):
    start = src.index(head)
    return src[start:src.index("\n}", start) + 2]


def install(root):
    win = root/'platform/windows'
    # SDL and Mesa manage actual hardware pixel formats on the CoreWindow.
    # Offer Wine the same guest framebuffer used in the private Linux runs.
    # Avoid treating CoreWindow as an HDC before SDL owns a window.
    p = win/'platform.cpp'
    s = p.read_text()
    fmt = function((root/'platform/linux/platform.cpp').read_text(), "int getPixelFormats(")
    fmt = replace(fmt, "    pfs[1].nSize = 40;", """    if (maxPfs < 3) return 0;
    pfs[1].nSize = 40;""")
    s = replace(s, function(s, "int getPixelFormats("), fmt)
    s = replace(s, function(s, "void Platform::openFileLocation("),
                'void Platform::openFileLocation(BString) { /* No Explorer in this app. */ }')
    s = replace(s, 'return StrStrIA(s1, s2);', '''if (!s1 || !s2) return nullptr;
    size_t n = strlen(s2);
    if (!n) return const_cast<char*>(s1);
    for (; *s1; ++s1)
        if (_strnicmp(s1, s2, n) == 0) return const_cast<char*>(s1);
    return nullptr;''')
    p.write_text(s)

    p = win/'platformOpenGL.cpp'
    s = p.read_text()
    a = s.index("static BHashTable<U32, HGLRC> contexts;")
    b = s.index("void PlatformOpenGL::init()", a)
    s = s[:a] + s[b:]
    s = replace(s, "hardwareListLoaded = queryOpenGL(formatsById, formats);",
                "hardwareListLoaded = false; // SDL selects the native pixel format.")
    p.write_text(s)

    # The runtime is supplied offline. No URLMon, desktop IME, shell or
    # desktop clipboard should be required by the packaged executable.
    p = root/'source/util/networkutils.cpp'
    s = p.read_text()
    a = s.index("#ifdef _WIN32")
    b = s.index("#else\n#include <curl/curl.h>", a)
    signature = function(s[a:b], 'bool downloadFile(').split('{', 1)[0]
    p.write_text(s[:a] + '#ifdef _WIN32\n' + signature + '''{
    errorMsg = BString::copy("This package uses local files only.");
    return false;
}

''' + s[b:])
    p = root/'lib/imgui/imconfig.h'
    p.write_text('#define IMGUI_DISABLE_WIN32_FUNCTIONS\n' + p.read_text(encoding='utf-8-sig'),
                 encoding='utf-8')


if __name__ == '__main__':
    install(Path(sys.argv[1]))
