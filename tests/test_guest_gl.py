#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run patched UWP GL callbacks against desktop Mesa and a bounded guest memory fixture.

Usage: python3 tests/test_guest_gl.py /path/to/unmodified/pinned/Boxedwine-uwp
Requires SDL2, OpenGL development files and a C++20 compiler.
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def function(src, name):
    pos = src.index(name)
    return src[pos:src.index('\n}', pos) + 2] + '\n'


def generate(upstream, work):
    gl = work / 'source/opengl'
    gl.mkdir(parents=True)
    files = ('glMarshalVertex.cpp', 'glcommon.cpp', 'glfunctions_ext1.cpp', 'glfunctions.h')
    for name in files:
        (gl / name).write_bytes((upstream / 'source/opengl' / name).read_bytes())
    for tool in ('vertex', 'multitex'):
        subprocess.run([sys.executable, ROOT / 'pc' / (tool + '.py'), work], check=True)
    vertex, common, ext, macros = [(gl / name).read_text() for name in files]
    thread = (upstream / 'include/kthread.h').read_text()
    ptr = function(thread, 'class OpenGLVetexPointer {').rstrip() + ';\n'
    fields = '\n'.join(re.findall(r'^    OpenGLVetexPointer gl\w+;', thread, re.M))
    sizes = (upstream / 'source/opengl/glMarshalSize.cpp').read_text()
    # Pull executable functions from generated source, not a copy of their logic.
    callbacks = function(sizes, 'U32 getDataSize(GLenum type) {')
    callbacks += vertex.split('#include "glMarshal.h"', 1)[1].rsplit('#endif', 1)[0]
    for name in ('k1EnableClient', 'glcommon_glViewport', 'glcommon_glGetPointerv',
                 'glcommon_glDisableClientState', 'gl_common_XMakeCurrent',
                 'gl_common_XMakeContextCurrent', 'glcommon_glDrawElements'):
        callbacks += function(common, 'void ' + name + '(CPU* cpu) {')
    callbacks += function(common, 'template <typename T>\nU32 getLargestValue')
    callbacks += function(common, 'U32 getLargestIndexInType(GLenum type')
    callbacks += '\n'.join(x for x in macros.splitlines() if x.startswith(
        ('GL_FUNCTION(ArrayElement,', 'GL_FUNCTION(DrawArrays,')))
    callbacks += '\n#undef GL_FUNCTION\n#define GL_FUNCTION(name,ret,params,args,body,post,log) void test##name(CPU* cpu){gl##name args;}\n'
    callbacks += next(x for x in macros.splitlines() if x.startswith('GL_FUNCTION(TexParameteri,'))+'\n'
    glnames = set(re.findall(r'\b(?:pgl|ext_gl)\w+', callbacks))
    dispatch = ''.join(f'auto {name}=&{name[name.index("gl"):]};\n' for name in sorted(glnames))
    (work / 'generated.inc').write_text(ptr + 'struct KThread {U32 currentContext=0;\n' +
                                        fields + '\n};\n' + dispatch + callbacks + '\n')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='k1-guest-gl-') as path:
        work = Path(path)
        generate(Path(sys.argv[1]).resolve(), work)
        sdk = shlex.split(subprocess.check_output(['sdl2-config', '--cflags', '--libs'], text=True))
        exe = work / 'guest'
        subprocess.run([os.getenv('CXX', 'g++'), '-std=c++20', '-O1', '-Wall', '-Wextra',
                        *shlex.split(os.getenv('CXXFLAGS', '')), '-I', work,
                        ROOT / 'tests/guest_gl.cpp', *sdk, '-lGL', '-o', exe], check=True)
        subprocess.run([exe], env=dict(os.environ, SDL_VIDEODRIVER='offscreen'), check=True)
