#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the generated X11 keyboard routing code with isolated windows."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "pc"))
from controls import patch_focus


def generate(upstream, tmp):
    target = tmp / "source/x11"
    target.mkdir(parents=True)
    files = ("xserver.h", "xserver.cpp", "x11common.cpp", "xwindow.cpp")
    for name in files:
        shutil.copyfile(upstream / "source/x11" / name, target / name)
    patch_focus(tmp)
    header, server, common, window = [(target / name).read_text() for name in files]
    assert "->inputFocus" not in common + window

    def block(source, signature):
        start = source.index(signature)
        return source[start:source.index("\n}", start) + 2] + "\n"

    fields = header[header.index("U64 keyboardFocus()"):header.index("XWindowPtr selectionWindow;")]
    fields += header[header.index("BOXEDWINE_MUTEX keyboardMutex;"):header.index("void pointerMovedParentToChild(")]
    (tmp / "focus_fields.inc").write_text(fields)
    hooks = block(server, "void XServer::sendDirections(")
    hooks += block(server, "U32 XServer::setInputFocus(")
    hooks += block(server, "int XServer::destroyWindow(")
    hooks += block(server, "void XServer::key(")
    hooks += block(common, "static void x11_GetInputFocus(")
    (tmp / "focus_dispatch.inc").write_text(hooks)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="k1focus-") as folder:
        tmp = Path(folder)
        generate(Path(sys.argv[1]).resolve(), tmp)
        binary = tmp / "check"
        subprocess.run([os.environ.get("CXX", "g++"), "-std=c++20", "-O2", "-pthread",
                        "-I", tmp, ROOT / "tests/k1_focus_test.cpp", "-o", binary], check=True)
        subprocess.run([binary], timeout=20, check=True)
