"""Write a three-resource ERF for Device Portal tests, using only generated pixels."""
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
from struct import pack, pack_into
import sys


def tpc(dxt5):
    # Bands with a bright diagonal. Each GPU block is one solid RGB565 color.
    blocks = bytearray()
    colors = (0x07ff, 0x0612, 0x02cb) if not dxt5 else (0xfac1, 0xfde2, 0xfbe4)
    for y in reversed(range(32)):
        for x in range(32):
            color = 0xffff if abs(y-x) <= 1 else colors[((x if dxt5 else y)//4) % 3]
            if dxt5:
                blocks.extend(pack('<BB6x', 255, 0))
            blocks.extend(pack('<HHI', color, 0, 0))
    return pack('<IfHHBB114x', len(blocks), 0, 128, 128, 4 if dxt5 else 2, 1) + blocks


def tga():
    header = pack('<BBB9xHHBB', 0, 0, 2, 128, 128, 24, 0x20)
    return header + b''.join(bytes((185, 104, 234) if (x//16 + y//16) % 2 else (83, 30, 56))
                             for y in range(128) for x in range(128))


def make_pack():
    entries = [(b'cyan_bc1', 3007, tpc(False)), (b'amber_bc3', 3007, tpc(True)),
               (b'violet_tga', 3, tga())]
    count = len(entries)
    table = 160 + count * 24
    data = bytearray(table + count * 8)
    pack_into('<8s9I', data, 0, b'ERF V1.0', 0, 0, count, 160, 160, table, 0, 0, 0xffffffff)
    for i, (name, kind, payload) in enumerate(entries):
        pack_into('<16sIHH', data, 160 + 24*i, name, i, kind, 0)
        pack_into('<II', data, table + 8*i, len(data), len(payload))
        data.extend(payload)
    return data


if __name__ == '__main__':
    Path(sys.argv[1]).write_bytes(make_pack())
