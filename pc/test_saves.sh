#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Linux: bash pc/test_saves.sh /path/to/Boxedwine-uwp
# Requires the pinned checkout, git, Python 3, C/C++20 compilers, SDL2 and zlib headers.
# No Wine profile, KOTOR files or user saves are read. Patch only a scratch copy.
set -euo pipefail
src=$(cd "${1:?Pass the path to the pinned Boxedwine-uwp checkout}" && pwd)
pc=$(cd "$(dirname "$0")" && pwd)
pin=5514667573e8a9f370fbe9c542ab5c682c5f5200
if [[ $(git -C "$src" rev-parse HEAD) != "$pin" ]]; then
    echo "Expected Boxedwine revision $pin" >&2
    exit 2
fi
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/source/io" "$work/pc"
cp "$pc/k1_save_backup.hpp" "$work/pc/"
git -C "$src" show "$pin:source/io/fsfilenode.cpp" > "$work/source/io/fsfilenode.cpp"
python3 "$pc/saves.py" "$work"
mini="$src/lib/zlib/contrib/minizip"
# Reproduce the pinned UWP header order and the decoder flag collision.
# The filesystem fixture below deliberately omits the read-only ZIP mount.
"${CXX:-g++}" -std=c++17 -DK1_BUNDLED_MINIZIP -I"$pc" -I"$mini" -I"$src/lib/zlib" \
    -fsyntax-only -x c++ - <<'CPP'
#include "unzip.h"
#undef OF
#define OF 0x00000800
#include "k1_save_recovery.hpp"
static_assert(OF==0x00000800);
CPP
for part in zip ioapi unzip; do
    "${CC:-cc}" -I"$mini" -c "$mini/$part.c" -o "$work/$part.o"
done
"${CXX:-g++}" -std=c++20 -include cstring -include algorithm -pthread \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -Wno-invalid-offsetof \
    -I"$src/include" -I"$src/source/io" -I"$src/lib/simde" -I/usr/include/SDL2 -I"$mini" \
    -DK1_BUNDLED_MINIZIP -DBOXEDWINE_64 -DBOXEDWINE_POSIX -DBOXEDWINE_MULTI_THREADED -DBOXEDWINE_LINUX -DSDL2=1 \
    "$pc/saves_test.cpp" "$work/source/io/fsfilenode.cpp" \
    "$src"/source/io/{fs,fsnode,fsfileopennode,fsopennode,fsdiropennode}.cpp \
    "$src"/source/util/{bstring,synchronization}.cpp "$src/platform/linux/platform.cpp" \
    "$work/zip.o" "$work/ioapi.o" -lz -o "$work/saves_test"
"$work/saves_test" "$work/fixture"
cat > "$work/recover.cpp" <<'CPP'
#include "k1_save_recovery.hpp"
#include <iostream>
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    std::filesystem::path state(argv[1]);
    k1save::recover(state,state/"KOTOR1_PC",std::cout);
}
CPP
"${CXX:-g++}" -std=c++17 -DK1_BUNDLED_MINIZIP -I"$pc" -I"$mini" -I"$src/lib/zlib" \
    "$work/recover.cpp" "$work/ioapi.o" "$work/unzip.o" -lz -o "$work/recover"
python3 - "$work" <<'PY'
from pathlib import Path
from zipfile import ZipFile
import shutil, subprocess, sys
root=Path(sys.argv[1])
backups=root/'K1-SaveBackups'
expected=root/'fixture'/'expected'
assert sorted(p.name for p in backups.iterdir())==['AUTOSAVE.zip','QUICKSAVE.zip']
for slot in expected.iterdir():
    with ZipFile(backups/(slot.name.split(' - ')[1]+'.zip')) as archive:
        assert archive.testzip() is None
        assert all(f.date_time==(1980,1,1,0,0,0) for f in archive.infolist())
        assert {name:archive.read(name) for name in archive.namelist()} == {
            file.relative_to(expected).as_posix():file.read_bytes() for file in slot.iterdir()}
print('PASS ZIP checksums, folder paths and byte-for-byte restoration of both slots')

def run():
    subprocess.run([root/'recover',root],check=True,capture_output=True)
def contents(path):
    return {p.name:p.read_bytes() for p in path.iterdir()}
def unchanged(path):
    before=contents(path)
    backup_names=set(backups.iterdir())
    run()
    assert contents(path)==before and set(backups.iterdir())==backup_names

saves=root/'KOTOR1_PC'/'saves'
saves.mkdir(parents=True)
for src in expected.iterdir():
    kind=src.name.split(' - ')[1]
    slot=saves/src.name
    original=contents(src)
    required=['GLOBALVARS.res','PARTYTABLE.res','savenfo.res','SAVEGAME.sav']
    if kind=='AUTOSAVE':
        required.append('pifo.ifo')
    for part in required:
        shutil.copytree(src,slot)
        (slot/part).unlink()
        if part=='pifo.ifo':
            payload=slot/'SAVEGAME.sav'
            payload.write_bytes(original[payload.name][:-1]+b'X')
            unchanged(slot)
            payload.write_bytes(original[payload.name])
        broken=contents(slot)
        inodes={p:p.stat().st_ino for p in slot.iterdir()}
        prior=set(backups.iterdir())
        run()
        saved,=set(backups.iterdir())-prior
        assert saved.name.startswith(kind+'-interrupted-') and contents(saved)==broken
        assert contents(slot)==original and all(p.stat().st_ino==inode for p,inode in inodes.items())
        unchanged(slot)
        shutil.rmtree(slot)
    run()
    assert not slot.exists()
print('PASS repairs each missing core file, including autosave pifo.ifo, preserves mismatches and interrupted bytes, leaves deleted slots absent')

slot=saves/'000000 - QUICKSAVE'
src=expected/slot.name
shutil.copytree(src,slot)
(slot/'Screen.tga').unlink()
unchanged(slot)
shutil.copyfile(src/'Screen.tga',slot/'Screen.tga')
(slot/'GLOBALVARS.res').unlink()
payload=slot/'SAVEGAME.sav'
data=payload.read_bytes()
payload.write_bytes(data[:-1]+b'X')
unchanged(slot)
payload.write_bytes(data)
(slot/'custom').write_bytes(b'mod')
unchanged(slot)
(slot/'custom').unlink()
manual=saves/'000002 - MANUAL'
shutil.copytree(slot,manual)
archive=backups/'QUICKSAVE.zip'
valid=archive.read_bytes()
with ZipFile(archive) as z:
    entries={n:z.read(n) for n in z.namelist()}
archive.write_bytes((backups/'AUTOSAVE.zip').read_bytes())
unchanged(slot)
archive.write_bytes(valid.replace(b'GVT V3.2',b'GVT V3.3',1))
unchanged(slot)
archive.write_bytes(valid[:-32])
unchanged(slot)
for invalid in ('name','extra','type'):
    with ZipFile(archive,'w') as z:
        for name,data in entries.items():
            if name.endswith('GLOBALVARS.res'):
                if invalid=='name':name='../escape'
                if invalid=='type':data=data[:-1]
            z.writestr(name,data)
        if invalid=='extra':z.writestr('../escape',b'unknown')
    unchanged(slot)
    assert not (backups/'escape').exists()
archive.write_bytes(valid)
run()
assert contents(slot)==contents(src) and not (manual/'GLOBALVARS.res').exists()
print('PASS skips thumbnail-only damage, mismatches, custom and manual saves, wrong slot and malformed ZIPs')
PY
