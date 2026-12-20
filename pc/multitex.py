#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Preserve guest viewports and per-context client arrays on the pinned GL host."""
from pathlib import Path
import sys


def once(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError("Unexpected Boxedwine source at " + old[:72])
    return text.replace(old, new)


def span(text, first, after, replacement):
    start = text.index(first)
    end = text.index(after, start + len(first))
    return text[:start] + replacement + text[end:]


STATE = r"""
#include <map>
#include <memory>
#include <mutex>
#include <vector>

U32 updateVertexPointer(CPU*, OpenGLVetexPointer*, U32);

// glClientActiveTexture selects a client array, independently of the server's
// glActiveTexture selector. Each selected array retains its own staging buffer.
namespace k1tex {
constexpr U32 units = 32;
enum Slot : U32 { Vertex, Normal, Color, Index, Edge, FirstTex, Slots = FirstTex + units };
struct Array : OpenGLVetexPointer {
    ~Array() { if (marshal_size) delete[] marshal; } // size 0 aliases guest memory
};
struct Frame {
    std::shared_ptr<Array> slot[Slots];
    U32 active = 0;
    U64 enabled = 0;
};
struct Context {
    Frame frame;
    std::vector<std::unique_ptr<Frame>> stack;
};

// The SDL host allocates globally unique GLX context IDs. A context may move
// to another thread. Only bind/destroy require a lock, never the draw path.
static std::mutex lock;
static std::map<U32, std::shared_ptr<Context>> contexts;
static thread_local std::shared_ptr<Context> current;

void bind(U32 id) {
    if (!id) { current.reset(); return; }
    std::lock_guard<std::mutex> guard(lock);
    auto& c = contexts[id];
    if (!c) c = std::make_shared<Context>();
    current = c;
}

void destroy(U32 id) {
    std::lock_guard<std::mutex> guard(lock);
    auto it = contexts.find(id);
    if (it == contexts.end()) return;
    if (current == it->second) current.reset();
    contexts.erase(it);
}

static Context& state() {
    if (!current) current = std::make_shared<Context>();
    return *current;
}

#ifndef DISABLE_GL_EXTENSIONS
static void selectUnit(GLenum unit) {
    if (ext_glClientActiveTexture) GL_FUNC(ext_glClientActiveTexture)(unit);
    else if (ext_glClientActiveTextureARB) GL_FUNC(ext_glClientActiveTextureARB)(unit);
    else kpanic("No GL client texture selector");
}

void selectClient(GLenum unit) {
    selectUnit(unit);
    // An out-of-range selector leaves the native state unchanged. Querying it
    // preserves the guest's error queue and avoids guessing the device limit.
    GLint actual = GL_TEXTURE0;
    GL_FUNC(pglGetIntegerv)(GL_CLIENT_ACTIVE_TEXTURE, &actual);
    if (static_cast<U32>(actual - GL_TEXTURE0) < units) state().frame.active = static_cast<U32>(actual - GL_TEXTURE0);
}
#endif

static U32 slotFor(GLenum cap) {
    switch (cap) {
    case GL_VERTEX_ARRAY: case GL_VERTEX_ARRAY_POINTER: return Vertex;
    case GL_NORMAL_ARRAY: case GL_NORMAL_ARRAY_POINTER: return Normal;
    case GL_COLOR_ARRAY: case GL_COLOR_ARRAY_POINTER: return Color;
    case GL_INDEX_ARRAY: case GL_INDEX_ARRAY_POINTER: return Index;
    case GL_EDGE_FLAG_ARRAY: case GL_EDGE_FLAG_ARRAY_POINTER: return Edge;
    case GL_TEXTURE_COORD_ARRAY: case GL_TEXTURE_COORD_ARRAY_POINTER: return FirstTex + state().frame.active;
    default: return Slots;
    }
}

void enable(GLenum cap, bool value) {
    U32 id = slotFor(cap);
    if (id == Slots) return;
    Frame& f = state().frame;
    const U64 bit = 1ULL << id;
    if (value) f.enabled |= bit;
    else f.enabled &= ~bit;
}

U32 address(GLenum pname) {
    U32 id = slotFor(pname);
    Frame& f = state().frame;
    return id < Slots && f.slot[id] ? f.slot[id]->ptr : 0;
}

// An array remains specified while disabled. Store its guest pointer or
// buffer offset independently from whether the next draw will consume it.
static GLvoid* assign(CPU* cpu, U32 id, GLint size, GLenum type, GLsizei stride, U32 ptr) {
    auto& slot = state().frame.slot[id];
    if (slot.use_count() != 1) slot = std::make_shared<Array>();
    slot->size = size;
    slot->type = type;
    slot->stride = stride;
    slot->ptr = ptr;
    slot->refreshEachCall = !ARRAY_BUFFER();
    if (!slot->refreshEachCall) return (GLvoid*)(uintptr_t)ptr;
    updateVertexPointer(cpu, slot.get(), 0);
    return slot->marshal;
}

// GL saves the pointers, not a copy of the underlying guest memory. The next
// pointer assignment detaches that slot while a saved frame references it.
void push(CPU* cpu) {
    Context& c = state();
    GLint depth = 0;
    const GLbitfield mask = ARG1;
    GL_FUNC(pglPushClientAttrib)(mask);
    GL_FUNC(pglGetIntegerv)(GL_CLIENT_ATTRIB_STACK_DEPTH, &depth);
    if (depth == GLint(c.stack.size()) + 1) {
        c.stack.emplace_back((mask & GL_CLIENT_VERTEX_ARRAY_BIT) ? new Frame(c.frame) : nullptr);
    }
}

void pop(CPU*) {
    Context& c = state();
    GLint depth = 0;
    GL_FUNC(pglPopClientAttrib)();
    GL_FUNC(pglGetIntegerv)(GL_CLIENT_ATTRIB_STACK_DEPTH, &depth);
    if (!c.stack.empty() && depth == GLint(c.stack.size()) - 1) {
        if (c.stack.back()) c.frame = *c.stack.back();
        c.stack.pop_back();
    }
}

static void refresh(CPU* cpu, U32 count) {
    if (!current || !current->frame.enabled) return;
    Frame& f = current->frame;
    U32 selected = f.active;
#ifndef DISABLE_GL_EXTENSIONS
    GLint buffer = 0;
    bool checked = false;
#endif
    U64 bits = f.enabled;
    for (U32 i = 0; bits; bits >>= 1, ++i) {
        if (!(bits & 1u)) continue;
        Array* p = f.slot[i].get();
        if (!p || !p->refreshEachCall) continue;
#ifndef DISABLE_GL_EXTENSIONS
        // A VBO bound after this pointer was specified must not turn a host
        // address into a buffer offset. Restore the binding after all units.
        if (!checked && (ext_glBindBuffer || ext_glBindBufferARB)) {
            GL_FUNC(pglGetIntegerv)(GL_ARRAY_BUFFER_BINDING, &buffer);
            checked = true;
            if (buffer) {
                if (ext_glBindBuffer) GL_FUNC(ext_glBindBuffer)(GL_ARRAY_BUFFER, 0);
                else GL_FUNC(ext_glBindBufferARB)(GL_ARRAY_BUFFER, 0);
            }
        }
#endif
        if (!updateVertexPointer(cpu, p, count)) continue;
        switch (i) {
        case Vertex: GL_FUNC(pglVertexPointer)(p->size, p->type, p->stride, p->marshal); continue;
        case Normal: GL_FUNC(pglNormalPointer)(p->type, p->stride, p->marshal); continue;
        case Color: GL_FUNC(pglColorPointer)(p->size, p->type, p->stride, p->marshal); continue;
        case Index: GL_FUNC(pglIndexPointer)(p->type, p->stride, p->marshal); continue;
        case Edge: GL_FUNC(pglEdgeFlagPointer)(p->stride, p->marshal); continue;
        }
        const U32 unit = i - FirstTex;
#ifndef DISABLE_GL_EXTENSIONS
        if (selected != unit) selectUnit(GL_TEXTURE0 + unit);
#endif
        selected = unit;
        GL_FUNC(pglTexCoordPointer)(p->size, p->type, p->stride, p->marshal);
    }
#ifndef DISABLE_GL_EXTENSIONS
    if (selected != f.active) selectUnit(GL_TEXTURE0 + f.active);
    if (buffer) {
        if (ext_glBindBuffer) GL_FUNC(ext_glBindBuffer)(GL_ARRAY_BUFFER, GLuint(buffer));
        else GL_FUNC(ext_glBindBufferARB)(GL_ARRAY_BUFFER, GLuint(buffer));
    }
#endif
}
}
"""

DECLARATIONS = """
namespace k1tex {
    void bind(U32);
    void destroy(U32);
    void enable(GLenum, bool);
    U32 address(GLenum);
    void push(CPU*);
    void pop(CPU*);
}

static void k1EnableClient(CPU* cpu) {
    const GLenum cap = ARG1;
    GL_FUNC(pglEnableClientState)(cap);
    k1tex::enable(cap, true);
}
"""


def patch(root):
    base = root / 'source/opengl'
    paths = [base / name for name in ('glMarshalVertex.cpp', 'glcommon.cpp', 'glfunctions_ext1.cpp')]
    vertex, common, ext = [p.read_text(encoding='utf-8') for p in paths]
    if 'const U64 elementBytes' not in vertex:
        raise RuntimeError('Run vertex.py before multitex.py')
    inc = '#include "glMarshal.h"'
    vertex = once(vertex, inc, inc + '\n' + STATE)
    # Route the five core arrays and multitexture through the same context
    # and push/pop path. Keep the host's separate fog and EXT arrays.
    vertex = span(vertex, '    if (cpu->thread->glVertextPointer.refreshEachCall)',
                  '#ifndef DISABLE_GL_EXTENSIONS', '    k1tex::refresh(cpu, count);\n')
    vertex = span(vertex, '    if (cpu->thread->glColorPointer.refreshEachCall)',
                  'GLvoid* marshalVetextPointer(', '}\n\n')
    for name, slot, size, kind in (
            ('Vetext', 'Vertex', 'size', 'type'),  # spelling used by the pinned host
            ('Normal', 'Normal', '3', 'type'),
            ('Color', 'Color', 'size', 'type'),
            ('Index', 'Index', '1', 'type'),
            ('TexCoord', 'FirstTex + k1tex::state().frame.active', 'size', 'type'),
            ('EdgeFlag', 'Edge', '1', 'GL_BYTE')):
        start = vertex.index('{', vertex.index('GLvoid* marshal' + name + 'Pointer(')) + 1
        end = vertex.index('\n}', start)
        vertex = (vertex[:start] +
                  f'\n    return k1tex::assign(cpu, k1tex::{slot}, {size}, {kind}, stride, ptr);' +
                  vertex[end:])
    vertex = span(vertex, '    cpu->thread->glVertextPointer.refreshEachCall = 0;',
                  '    if (ARRAY_BUFFER()) {', '''    auto& f = k1tex::state().frame;
    const bool textured = interleavedHasTexture(format);
    // glInterleavedArrays owns the fields it specifies, and disables others.
    f.slot[k1tex::Vertex].reset();
    if (interleavedHasColor(format)) f.slot[k1tex::Color].reset();
    if (interleavedHasNormal(format)) f.slot[k1tex::Normal].reset();
    if (textured) f.slot[k1tex::FirstTex + f.active].reset();
    k1tex::enable(GL_TEXTURE_COORD_ARRAY, textured);
    k1tex::enable(GL_VERTEX_ARRAY, true);
    k1tex::enable(GL_COLOR_ARRAY, interleavedHasColor(format));
    k1tex::enable(GL_NORMAL_ARRAY, interleavedHasNormal(format));
    k1tex::enable(GL_EDGE_FLAG_ARRAY, false);
    k1tex::enable(GL_INDEX_ARRAY, false);
''')

    common = once(common, inc, inc + '\n' + DECLARATIONS)
    # The upstream UWP path stretches every (0,0) viewport to the system
    # display mode. K1Scale already presents the game's guest-size rectangle.
    # Preserve the requested viewport, including small offscreen passes.
    common = span(common, '    GLint y = ARG2;\n#ifndef BOXEDWINE_UWP',
                  '    GL_FUNC(pglViewport)(x, y, width, height);', '''    GLint y = ARG2;
    GLsizei width = ARG3;
    GLsizei height = ARG4;
''')
    common = once(common, 'cpu->thread->glTexCoordPointer.refreshEachCall = 0;', 'k1tex::enable(cap, false);')
    for field in ('Color', 'Normal', 'Vertext', 'Index', 'EdgeFlag'):
        common = once(common, f'cpu->thread->gl{field}Pointer.refreshEachCall = 0;', 'k1tex::enable(cap, false);')
    # gl.c passes the output address directly, not a pointer to an address.
    common = span(common, 'void glcommon_glGetPointerv(CPU* cpu) {', '\n}', '''void glcommon_glGetPointerv(CPU* cpu) {
    cpu->memory->writed(ARG2, k1tex::address(ARG1));''')
    anchor = '    gl_callback[kXCreateContext] = gl_common_XCreateContext;'
    common = once(common, anchor, '''    gl_callback[EnableClientState] = k1EnableClient;
    gl_callback[PushClientAttrib] = k1tex::push;
    gl_callback[PopClientAttrib] = k1tex::pop;
''' + anchor)
    anchor = '    KNativeSystem::getOpenGL()->glDestroyContext(cpu->thread, ARG2);'
    common = once(common, anchor, anchor + '\n    k1tex::destroy(ARG2);')
    anchor = '    EAX = KNativeSystem::getOpenGL()->glMakeCurrent(thread, d, ctx) ? True : False;'
    if common.count(anchor) != 2:
        raise RuntimeError('Expected both GLX context binding entry points')
    # Both GLX entry points must leave the previous context on failure.
    assign = '    thread->currentContext = ctx;'
    common = once(common, anchor + '\n' + assign, anchor)
    common = once(common, assign + '\n' + anchor, anchor)
    common = common.replace(anchor, anchor + '''
    if (EAX) {
        thread->currentContext = ctx;
        k1tex::bind(ctx);
    }''')

    ext = once(ext, inc, inc + '''
namespace k1tex { void selectClient(GLenum); }
U32 getLargestIndexInType(GLenum, GLsizei, GLvoid*);
void glcommon_glGetPointerv(CPU*);
''')
    ext = span(ext, 'void glcommon_glGetPointervEXT(CPU* cpu) {', 'void glcommon_glGetProgramBinary(',
               'void glcommon_glGetPointervEXT(CPU* cpu) { glcommon_glGetPointerv(cpu); }\n')
    ext = once(ext, 'marshalColorPointer(cpu, ARG1, ARG2, ARG3, ARG4)',
               'marshalColorPointer(cpu, ARG1, ARG2, ARG3, ARG5)')
    for suffix in ('', 'ARB'):
        func = 'glClientActiveTexture' + suffix
        ext = span(ext, '    if (!ext_' + func + ')', '    GL_LOG ("' + func + ' GLenum',
                   '    {\n    k1tex::selectClient(ARG1);\n')
    # The generated range wrappers skipped all vertex-array refreshes, unlike
    # glDrawElements. A client-side index list can be much shorter than "end".
    for suffix in ('', 'EXT'):
        func = 'GL_FUNC(ext_glDrawRangeElements' + suffix + ')'
        ext = once(ext, '    ' + func + '(ARG1, ARG2, ARG3, ARG4, ARG5, ELEMENT_ARRAY_BUFFER()?(GLvoid*)pARG6:marshalType(cpu, ARG5, ARG4, ARG6));',
                   '''    const bool bound = ELEMENT_ARRAY_BUFFER();
    GLvoid* indices = bound ? (GLvoid*)pARG6 : marshalType(cpu, ARG5, ARG4, ARG6);
    if (ARG4 && (bound || indices)) {
        const U32 last = bound ? ARG3 : getLargestIndexInType(ARG5, ARG4, indices);
        if (last != 0xffffffffu) updateVertexPointers(cpu, last + 1);
    }
    ''' + func + '(ARG1, ARG2, ARG3, ARG4, ARG5, indices);')
    for path, text in zip(paths, (vertex, common, ext)):
        path.write_text(text, encoding='utf-8')


if __name__ == '__main__':
    patch(Path(sys.argv[1]).resolve())
