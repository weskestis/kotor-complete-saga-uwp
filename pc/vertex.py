# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import sys

def once(src, before, after):
    if src.count(before) != 1:
        raise RuntimeError('Unexpected GL source near ' + before[:60])
    return src.replace(before, after)

def patch(root):
    path=root/'source/opengl/glMarshalVertex.cpp'
    src=path.read_text(encoding='utf-8')
    old='U32 datasize = count * p->size * (p->stride?p->stride:getDataSize(p->type));'
    assert src.count(old)==1 and src.count('free(p->marshal);')==2
    src=src.replace(old,'''// GL stride is already in bytes and includes all packed attributes.
        // The last vertex only needs the active field, not a full extra stride.
        const U64 elementBytes = static_cast<U64>(p->size) * getDataSize(p->type);
        const U64 strideBytes = p->stride ? p->stride : elementBytes;
        const U64 span = count ? (count - 1ULL) * strideBytes + elementBytes : 0;
        if (span > 0xffffffffULL || span + p->ptr > 0x100000000ULL) {
            kpanic("Invalid vertex array dimensions");
            return 0;
        }
        U32 datasize = static_cast<U32>(span);''')
    src=src.replace('free(p->marshal);','delete[] p->marshal;')
    # The same descriptor can now also be owned by a saved client-array
    # frame. Leave it intact if allocating a larger staging buffer fails.
    src=once(src,'''        if (p->marshal_size < datasize) {
            if (p->marshal_size) {
                delete[] p->marshal;
            }
            p->marshal = new unsigned char[datasize];''','''        if (p->marshal_size < datasize) {
            auto* next = new unsigned char[datasize];
            if (p->marshal_size) delete[] p->marshal;
            p->marshal = next;''')
    src=src.replace('glNormalPointer.size = cpu->thread->glVertextPointer.size;', 'glNormalPointer.size = 3;')
    src=src.replace('glNormalPointer.size = 1;', 'glNormalPointer.size = 3;')
    src=src.replace('        cpu->memory->memcpy(p->marshal, p->ptr, datasize);','''        if (!cpu->memory->canRead(p->ptr, datasize)) {
            kpanic("Unreadable vertex array address=%x size=%u count=%u stride=%u type=%x fields=%u", p->ptr, datasize, count, p->stride, p->type, p->size);
            return 0;
        }
        cpu->memory->memcpy(p->marshal, p->ptr, datasize);''')
    path.write_text(src,encoding='utf-8')
    # The marshaler takes a count, not a final index. Empty draws must never
    # try to read the first element of an array or dereference the index list.
    path=path.with_name('glfunctions.h')
    src=path.read_text(encoding='utf-8')
    # KOTOR sends the settings value 0 (disabled) to OpenGL, where
    # GL_TEXTURE_MAX_ANISOTROPY_EXT uses 1 for no anisotropic filtering.
    # Leave every other integer texture parameter and nonzero choice intact.
    old='GL_FUNCTION(TexParameteri, void, (GLenum target, GLenum pname, GLint param), (ARG1, ARG2, ARG3),'
    src=once(src,old,old.replace('ARG2, ARG3)', 'ARG2, (ARG1==GL_TEXTURE_2D && ARG2==0x84FE && ARG3==0 ? 1 : ARG3))'))
    src=once(src, 'updateVertexPointers(cpu, ARG1);', 'if (GLint(ARG1) >= 0) updateVertexPointers(cpu, ARG1 + 1);')
    src=once(src, 'updateVertexPointers(cpu, ARG2+ARG3);',
             'if (GLint(ARG2) >= 0 && GLsizei(ARG3) > 0) updateVertexPointers(cpu, ARG2 + ARG3);')
    path.write_text(src,encoding='utf-8')
    path=path.with_name('glcommon.cpp')
    src=path.read_text(encoding='utf-8')
    src=once(src, '    U32 indices = ARG4;\n    GLvoid* p = nullptr;', '''    U32 indices = ARG4;
    if (count <= 0) {
        GL_FUNC(pglDrawElements)(mode, count, type, nullptr);
        return;
    }
    GLvoid* p = nullptr;''')
    path.write_text(src,encoding='utf-8')

if __name__=='__main__':
    patch(Path(sys.argv[1]))
