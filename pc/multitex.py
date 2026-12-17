#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Keep independent guest texture-coordinate arrays on the pinned Boxedwine GL host."""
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
struct Array : OpenGLVetexPointer {
    ~Array() { if (marshal_size) delete[] marshal; } // size 0 aliases guest memory
};
struct Frame {
    std::shared_ptr<Array> slot[units];
    U32 active = 0;
    U32 enabled = 0;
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

void enable(bool value) {
    Frame& f = state().frame;
    const U32 bit = 1u << f.active;
    if (value) f.enabled |= bit;
    else f.enabled &= ~bit;
}

U32 address() {
    Frame& f = state().frame;
    return f.slot[f.active] ? f.slot[f.active]->ptr : 0;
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
    for (U32 bits = f.enabled, i = 0; bits; bits >>= 1, ++i) {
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
#ifndef DISABLE_GL_EXTENSIONS
        if (selected != i) selectUnit(GL_TEXTURE0 + i);
#endif
        selected = i;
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

POINTER = r"""GLvoid* marshalTexCoordPointer(CPU* cpu, GLint size, GLenum type, GLsizei stride, U32 ptr) {
    auto& f = k1tex::state().frame;
    auto& slot = f.slot[f.active];
    if (slot.use_count() != 1) slot = std::make_shared<k1tex::Array>();
    slot->size = size;
    slot->type = type;
    slot->stride = stride;
    slot->ptr = ptr;
    slot->refreshEachCall = !ARRAY_BUFFER();
    if (!slot->refreshEachCall) return (GLvoid*)(uintptr_t)ptr;
    updateVertexPointer(cpu, slot.get(), 0);
    return slot->marshal;
}

"""

DECLARATIONS = """
namespace k1tex {
    void bind(U32);
    void destroy(U32);
    void enable(bool);
    U32 address();
    void push(CPU*);
    void pop(CPU*);
}

static void k1EnableClient(CPU* cpu) {
    const GLenum cap = ARG1;
    GL_FUNC(pglEnableClientState)(cap);
    if (cap == GL_TEXTURE_COORD_ARRAY) k1tex::enable(true);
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
    vertex = span(vertex, '    if (cpu->thread->glTexCoordPointer.refreshEachCall)',
                  '    if (cpu->thread->glEdgeFlagPointer.refreshEachCall)',
                  '    k1tex::refresh(cpu, count);\n\n')
    vertex = span(vertex, 'GLvoid* marshalTexCoordPointer(', 'GLvoid* marshalEdgeFlagPointer(', POINTER)
    vertex = once(vertex, '''    if (interleavedHasTexture(format)) {
        cpu->thread->glTexCoordPointer.refreshEachCall = 0;
    }''', '''    auto& f = k1tex::state().frame;
    const bool textured = interleavedHasTexture(format);
    k1tex::enable(textured);
    if (textured) f.slot[f.active].reset(); // owned by glInterleavedArrays''')

    common = once(common, inc, inc + '\n' + DECLARATIONS)
    common = once(common, 'cpu->thread->glTexCoordPointer.refreshEachCall = 0;', 'k1tex::enable(false);')
    common = once(common, 'cpu->memory->writed(cpu->memory->readd(ARG2), cpu->thread->glTexCoordPointer.ptr);',
                  'cpu->memory->writed(ARG2, k1tex::address());')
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
    common = common.replace(anchor, anchor + '\n    if (EAX) k1tex::bind(ctx);')

    ext = once(ext, inc, inc + '''
namespace k1tex { void selectClient(GLenum); }
U32 getLargestIndexInType(GLenum, GLsizei, GLvoid*);
''')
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
