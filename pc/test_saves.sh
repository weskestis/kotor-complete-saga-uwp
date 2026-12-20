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
#include "k1_save_backup.hpp"
static_assert(OF==0x00000800);
CPP
for part in zip ioapi; do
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
python3 - "$work" <<'PY'
from pathlib import Path
from zipfile import ZipFile
import sys
root=Path(sys.argv[1])
backups=root/'K1-SaveBackups'
expected=root/'fixture'/'expected'
assert sorted(p.name for p in backups.iterdir())==['AUTOSAVE.zip','QUICKSAVE.zip']
for slot in expected.iterdir():
    with ZipFile(backups/(slot.name.split(' - ')[1]+'.zip')) as archive:
        assert archive.testzip() is None
        assert {name:archive.read(name) for name in archive.namelist()} == {
            file.relative_to(expected).as_posix():file.read_bytes() for file in slot.iterdir()}
print('PASS ZIP checksums, folder paths and byte-for-byte restoration of both slots')
PY
