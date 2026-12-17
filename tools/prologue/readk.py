# SPDX-License-Identifier: GPL-3.0-or-later
import struct,collections,os
from pathlib import Path
from collections import Counter
game=Path(os.environ['KOTOR_GAME_DIR']).resolve(strict=True)
key=(game/'chitin.key').read_bytes()
nf,nk,ft,kt=struct.unpack_from('<IIII',key,8)
bif=[]
def dec(s):return s.split(b'\x00',1)[0].decode('latin1').replace('\\','/').lower()
for i in range(nf):
    sz,off,length,drive=struct.unpack_from('<IIHH',key,ft+12*i)
    bif.append(dec(key[off:off+length]))
entries={}
for i in range(nk):
    name,kind,ref=struct.unpack_from('<16sHI',key,kt+22*i)
    entries[dec(name),kind]=(bif[ref>>20],ref&0xfffff)
if __name__=='__main__':
    print(nf,nk,ft,kt,Counter((v[0],t) for (n,t),v in entries.items() if t in (2002,3008,2016,3000)))
    print({(n,t):v for (n,t),v in entries.items() if n.startswith('end_m') and t in (2016,3000)})
def getref(name,kind):
    path,id=entries[name,kind]
    target=(game/path).resolve(strict=True)
    if not target.is_relative_to(game/'data') or target.suffix!='.bif':
        raise ValueError('Unexpected BIF path in the KEY index')
    with target.open('rb') as src:
        h=src.read(20)
        start=struct.unpack_from('<I',h,16)[0]
        src.seek(start+16*id)
        ids,off,ln,typ=struct.unpack('<4I',src.read(16))
        assert typ==kind
        src.seek(off)
        return src.read(ln)
