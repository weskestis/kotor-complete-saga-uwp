#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Usage: bash tests/test_k1.sh [unmodified pinned Boxedwine source]
# Requires Linux, C++20, Python 3, SDL2, zlib, OpenGL and software Mesa.
# This suite uses synthetic fixtures only. It does not launch the game.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cxx=("${CXX:-g++}" -std=c++20 -O2 -Wall -Wextra -Werror -pthread)
read -ra sdlflags <<<"$(sdl2-config --cflags)"
read -ra sdllibs <<<"$(sdl2-config --libs)"
for part in controls launch import; do
    "${cxx[@]}" "pc/${part}_test.cpp" -lz -o "$work/$part"
done
"$work/controls"
"${cxx[@]}" tests/turret_test.cpp -o "$work/turret"
"$work/turret"
"$work/launch" "$work/launch-data"
"$work/import" "$work/import-data"
"${cxx[@]}" tests/serum_test.cpp -o "$work/serum"
"$work/serum"
"${cxx[@]}" tests/boarding_test.cpp -o "$work/boarding"
"$work/boarding"
"${cxx[@]}" tests/k1_quest_test.cpp -o "$work/quests"
"$work/quests"
"${cxx[@]}" tests/k1_movie_test.cpp -o "$work/movie"
"$work/movie" "$work/movie-data"
"${cxx[@]}" tests/k1_dispatch_test.cpp -o "$work/dispatch"
"$work/dispatch"
"${cxx[@]}" tests/k1_pacing_test.cpp -o "$work/pacing"
"$work/pacing"
"${cxx[@]}" tests/k1_motion_test.cpp -o "$work/motion"
"$work/motion"
"${cxx[@]}" tests/k1_audio_test.cpp "${sdlflags[@]}" "${sdllibs[@]}" -o "$work/audio"
SDL_AUDIODRIVER=dummy "$work/audio"
"${cxx[@]}" tests/bridge_test.cpp "${sdlflags[@]}" "${sdllibs[@]}" -lGL -o "$work/bridge"
SDL_VIDEODRIVER=offscreen LIBGL_ALWAYS_SOFTWARE=1 "$work/bridge"
python3 -B tests/test_verify_game.py
if [[ -n "${1:-}" ]]; then
    python3 -B tests/test_pointer.py "$1"
    python3 -B tests/test_pointer_queries.py "$1"
    python3 -B tests/test_grab.py "$1"
    python3 -B tests/test_unmap.py "$1"
    python3 -B tests/test_geometry.py "$1"
    python3 -B tests/test_hidden_focus.py "$1"
    python3 -B tests/test_k1_focus.py "$1"
    bash pc/test_saves.sh "$1"
    python3 -B tests/test_guest_gl.py "$1"
    python3 -B tests/test_k1_workers.py "$1"
fi
