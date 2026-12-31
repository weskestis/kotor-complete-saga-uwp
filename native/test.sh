#!/usr/bin/env bash
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
cxx="${CXX:-g++}"
flags=(-std=c++20 -I"$here/core" -O2 -Wall -Wextra -Werror -pedantic)
if [ "${SANITIZE:-0}" = 1 ]; then
  flags+=(-O1 -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
fi
"$cxx" "${flags[@]}" "$here"/core/*.cpp "$here"/tests/*.cpp -lz -o "$out/test"
"$out/test" "$@"
if [ -n "${K1_REFERENCE:-}" ]; then
  : "${1:?Pass your installed game directory to run differential tests}"
  python3 "$here/tools/reference.py" "$K1_REFERENCE" "$out/reference.inc"
  "$cxx" -std=c++20 -O2 -I"$here/core" -I"$out" \
    "$here"/core/{level,catalog,resources}.cpp "$here/tools/differential.cpp" -o "$out/compare"
  "$out/compare" "$1"
fi
