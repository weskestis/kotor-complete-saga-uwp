#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Pack a private installed English KOTOR I copy for the Xbox importer.

python pc/make_bundle.py /path/to/game /private/output [--single]
python pc/make_bundle.py --split /path/to/KOTOR1.k1pack /private/volumes

The inputs stay private. Don't run this on a public build server.
"""
import argparse
from contextlib import ExitStack
from pathlib import Path
from struct import Struct
import zlib

MAGIC = b'K1PACK01'
HEAD = Struct('<8sHHIIQ')  # magic, 1-based index, count, index size + CRC, payload on volume
COUNT = Struct('<I')
ITEM = Struct('<QQIH')    # expanded, compressed, CRC32 of file, ASCII path length
MIB = 1024 ** 2
MAX_BYTES = 8 * 1024 * MIB
BLOCK = 512 * 1024
FOLDERS = {s.lower(): s for s in (
    'data', 'modules', 'rims', 'lips', 'movies', 'streammusic', 'streamsounds', 'streamwaves',
    'TexturePacks', 'miles', 'Override')}
FILES = {s.lower(): s for s in (
    'dialog.tlk', 'chitin.key', 'swkotor.exe', 'Mss32.dll', 'binkw32.dll', 'patch.erf')}
NEEDED = set(FILES.values()) - {'patch.erf'} | {
    'data/models.bif', 'data/scripts.bif', 'data/2da.bif', 'data/templates.bif',
    'modules/end_m01aa.rim', 'modules/end_m01aa_s.rim', 'modules/sta_m45ad_s.rim',
    'TexturePacks/swpc_tex_gui.erf', 'TexturePacks/swpc_tex_tpa.erf', 'data/sounds.bif',
    'streammusic/al_en_rmmtarlrg.wav', 'streammusic/57.wav', 'movies/hspace.bik', 'movies/01a.bik'}
RESERVED = {'con', 'prn', 'aux', 'nul', 'conin$', 'conout$'}
RESERVED.update(kind + str(i) for kind in ('com', 'lpt') for i in range(10))


def check(ok, why):
    if not ok:
        raise ValueError(why)


def filename(i, count):
    return 'KOTOR1.k1pack' if count == 1 else f'KOTOR1_{i:02d}.k1pack'


def gather(root):
    rows = {}
    seen = set()
    canonical = {name.lower(): name for name in NEEDED}
    check(root.is_dir(), 'Pass the folder with swkotor.exe, chitin.key and data.')
    for path in root.rglob('*'):
        parts = path.relative_to(root).parts
        top = parts[0].lower()
        if top not in FOLDERS and top not in FILES:
            continue  # In particular, no saves, temporary game files, settings or launchers.
        check(not path.is_symlink() and root in path.resolve().parents, f'Unsafe input {path}')
        if path.is_dir():
            continue
        check(path.is_file(), f'Not a file: {path}')
        if len(parts) == 1:
            check(top in FILES, f'Expected a game folder: {path}')
            name = FILES[top]
        else:
            check(top in FOLDERS, f'Unexpected directory: {path}')
            name = '/'.join((FOLDERS[top], *parts[1:]))
            name = canonical.get(name.lower(), name)
        check(len(name) <= 196 and len(parts) <= 12, f'Path too long: {path}')
        for part in name.split('/'):
            check(part and not part.endswith(('.', ' ')) and
                  part.lower().split('.')[0].rstrip() not in RESERVED and
                  all(32 <= ord(c) <= 126 and c not in '<>:"\\|?*~' for c in part),
                  f'Unsafe path component: {part!r} in {path}')
        check(name.lower() not in seen, 'Case collision: ' + name)
        seen.add(name.lower())
        size = path.stat().st_size
        check(size <= 2 * 1024 * MIB, 'Oversize file ' + name)
        rows[name] = (path, size)
    missing = sorted(NEEDED.difference(rows))
    check(not missing, 'Missing PC files: ' + ', '.join(missing))
    check(all(rows[name][1] for name in NEEDED), 'Required game file is empty')
    # A case-sensitive source can have data/Foo and data/foo/child. These
    # cannot both exist on Xbox and the importer rejects the entire index.
    for name in seen:
        parent = name.rpartition('/')[0]
        while parent:
            check(parent not in seen, f'File used as a directory: {parent}')
            parent = parent.rpartition('/')[0]
    check(len(rows) <= 100000 and sum(size for _, size in rows.values()) <= MAX_BYTES,
          'Too many files or total size exceeds 8 GiB')
    # Publish the executable last, even if installation is interrupted.
    return sorted(rows.items(), key=lambda r: (r[0] == 'swkotor.exe', r[0]))


class Volumes:
    def __init__(self, folder, limit, index_size):
        check(4 < index_size <= 16 * MIB and index_size + HEAD.size < limit, 'Index too large')
        folder.mkdir(parents=True, exist_ok=True)
        check(not list(folder.glob('KOTOR1*.k1pack')), 'Use a fresh output directory')
        self.folder = folder
        self.limit = limit
        self.index_size = index_size
        self.parts = []
        self.open_part()
        self.file.seek(index_size, 1)

    def open_part(self):
        number = len(self.parts) + 1
        check(number <= 64, 'Too many parts, increase --part-mib')
        p = self.folder / f'KOTOR1_{number:02d}.packing'
        self.file = p.open('xb')
        self.parts.append(p)
        self.file.seek(HEAD.size)

    def append(self, data):
        view = memoryview(data)
        while view:
            room = self.limit - self.file.tell()
            if room == 0:
                self.file.close()
                self.open_part()
                continue
            n = min(room, len(view))
            self.file.write(view[:n])
            view = view[n:]

    def finish(self, index):
        self.file.close()
        check(len(index) == self.index_size, 'Index length changed')
        count = len(self.parts)
        checksum = zlib.crc32(index)
        # Publish the first volume last so readers cannot start early.
        for pos in reversed(range(count)):
            path = self.parts[pos]
            size = path.stat().st_size
            payload = size - HEAD.size - (0 if pos else self.index_size)
            with path.open('r+b') as dst:
                dst.write(HEAD.pack(MAGIC, pos + 1, count, self.index_size, checksum, payload))
                if pos == 0:
                    dst.write(index)
            dest = self.folder / filename(pos + 1, count)
            check(not dest.exists(), f'Output already exists: {dest}')
            path.rename(dest)
            # On failure, clean up earlier renames as well as .packing files.
            self.parts[pos] = dest
        completed, self.parts = self.parts, []
        for dest in completed:
            size = dest.stat().st_size
            print(f'{dest.name}   {size:,} bytes', flush=True)

    def cleanup(self):
        self.file.close()
        for p in self.parts:
            p.unlink(missing_ok=True)


def pack(src, folder, limit, level):
    check(src not in (folder, *folder.parents), 'Use an output location outside the game folder')
    rows = gather(src)
    size = COUNT.size + sum(ITEM.size + len(name) for name, _ in rows)
    total = sum(n for _, (_, n) in rows)
    print(f'{len(rows)} files, {total:,} bytes', flush=True)
    with ExitStack() as stack:
        dst = Volumes(folder, limit, size)
        stack.callback(dst.cleanup)
        index = bytearray(COUNT.pack(len(rows)))
        copied = report = 0
        for name, (path, expected) in rows:
            crc = stored = expanded = 0
            encoder = zlib.compressobj(level, zlib.DEFLATED, -15)
            with path.open('rb') as src_file:
                while block := src_file.read(BLOCK):
                    expanded += len(block)
                    check(expanded <= expected, f'Input changed: {path}')
                    crc = zlib.crc32(block, crc)
                    chunk = encoder.compress(block)
                    dst.append(chunk)
                    stored += len(chunk)
                    copied += len(block)
                    if copied >= report:
                        print(f'{copied * 100 // total}%  {name}', flush=True)
                        report += max(1, total // 25)
                check(expanded == expected, f'Input changed: {path}')
                tail = encoder.flush()
                stored += len(tail)
                dst.append(tail)
            index += ITEM.pack(expanded, stored, crc, len(name)) + name.encode('ascii')
        dst.finish(index)


def split(src, folder, limit):
    with src.open('rb') as f, ExitStack() as stack:
        header = f.read(HEAD.size)
        check(len(header) == HEAD.size, 'Truncated pack header')
        magic, number, count, size, crc, stored = HEAD.unpack(header)
        check(magic == MAGIC and number == count == 1 and 4 < size <= 16 * MIB and
              0 < stored <= MAX_BYTES + 256 * MIB and
              stored + size + HEAD.size == src.stat().st_size, 'Invalid single pack')
        index = f.read(size)
        check(len(index) == size and zlib.crc32(index) == crc, 'Index CRC mismatch')
        dst = Volumes(folder, limit, size)
        stack.callback(dst.cleanup)
        while chunk := f.read(BLOCK):
            stored -= len(chunk)
            check(stored >= 0, f'Input changed: {src}')
            dst.append(chunk)
        check(stored == 0, f'Input changed: {src}')
        dst.finish(index)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--single', action='store_true', help='One KOTOR1.k1pack for inclusion in an MSIX')
    mode.add_argument('--split', action='store_true', help='Split an existing one-volume .k1pack')
    parser.add_argument('--part-mib', type=int, default=460)
    parser.add_argument('--level', type=int, choices=range(1, 10), default=4)
    args = parser.parse_args()
    check(1 <= args.part_mib <= 460, 'Choose a part size from 1 to 460 MiB')
    cap = MAX_BYTES + 256 * MIB if args.single else args.part_mib * MIB
    if args.split:
        split(args.source.resolve(), args.output.resolve(), cap)
    else:
        pack(args.source.resolve(), args.output.resolve(), cap, args.level)
