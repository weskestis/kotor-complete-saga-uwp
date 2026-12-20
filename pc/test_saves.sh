#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Linux: bash pc/test_saves.sh /path/to/Boxedwine-uwp
# Requires the pinned checkout, git, Python 3, g++ (C++20) and SDL2 headers.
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
mkdir -p "$work/source/io"
git -C "$src" show "$pin:source/io/fsfilenode.cpp" > "$work/source/io/fsfilenode.cpp"
python3 "$pc/saves.py" "$work"
"${CXX:-g++}" -std=c++20 -include cstring -include algorithm -pthread \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -Wno-invalid-offsetof \
    -I"$src/include" -I"$src/source/io" -I"$src/lib/simde" -I/usr/include/SDL2 \
    -DBOXEDWINE_64 -DBOXEDWINE_POSIX -DBOXEDWINE_MULTI_THREADED -DBOXEDWINE_LINUX -DSDL2=1 \
    "$pc/saves_test.cpp" "$work/source/io/fsfilenode.cpp" \
    "$src"/source/io/{fs,fsnode,fsfileopennode,fsopennode,fsdiropennode}.cpp \
    "$src"/source/util/{bstring,synchronization}.cpp "$src/platform/linux/platform.cpp" \
    -o "$work/saves_test"
"$work/saves_test" "$work/fixture"
