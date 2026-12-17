# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import sys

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
    src=src.replace('glNormalPointer.size = cpu->thread->glVertextPointer.size;', 'glNormalPointer.size = 3;')
    src=src.replace('glNormalPointer.size = 1;', 'glNormalPointer.size = 3;')
    src=src.replace('        cpu->memory->memcpy(p->marshal, p->ptr, datasize);','''        if (!cpu->memory->canRead(p->ptr, datasize)) {
            kpanic("Unreadable vertex array address=%x size=%u count=%u stride=%u type=%x fields=%u", p->ptr, datasize, count, p->stride, p->type, p->size);
            return 0;
        }
        cpu->memory->memcpy(p->marshal, p->ptr, datasize);''')
    path.write_text(src,encoding='utf-8')

if __name__=='__main__':
    patch(Path(sys.argv[1]))
