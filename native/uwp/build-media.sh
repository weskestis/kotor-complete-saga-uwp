#!/usr/bin/env bash
# Build the minimal static PC media readers under the x64 VS developer shell.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root/deps/FFmpeg"
export PATH="$(dirname "$(command -v cl.exe)"):/usr/bin:$PATH"
command -v cl.exe
command -v link.exe
command -v make
trap 'tail -65 ffbuild/config.log 2>/dev/null || true' ERR
./configure --toolchain=msvc --arch=x86_64 --target-os=win32 \
  --disable-autodetect --disable-doc --disable-programs --disable-debug \
  --disable-network --disable-asm --disable-swscale --disable-swresample \
  --disable-avfilter --disable-avdevice --disable-everything \
  --enable-static --disable-shared --disable-w32threads --disable-pthreads \
  --enable-decoder=bink,binkaudio_dct,binkaudio_rdft,mp3float,pcm_s16le,pcm_u8,adpcm_ima_wav \
  --enable-demuxer=bink,mp3,wav --enable-parser=mpegaudio \
  --extra-cflags="-MD -DWINAPI_FAMILY=WINAPI_FAMILY_APP -D_WIN32_WINNT=0x0A00" \
  --extra-ldflags="-APPCONTAINER" --extra-libs="windowsapp.lib"
grep -q '^#define HAVE_UWP 1' config.h
grep -q '^#define CONFIG_BINK_DECODER 1' config_components.h
grep -q '^#define CONFIG_MP3FLOAT_DECODER 1' config_components.h
trap - ERR
# Fresh tree per build, so MSYS2's broken MSVC header-dependency awk
# command is unnecessary. Keep the actual compiler and linker unchanged.
make -j4 CCDEP= CXXDEP= ASDEP= HOSTCCDEP=
mkdir -p ../media
for name in avcodec avformat avutil; do
  lib=$(find "lib$name" -maxdepth 1 \( -name '*.lib' -o -name '*.a' \) -type f -print -quit)
  test -s "$lib"
  cp "$lib" "../media/$name.lib"
done
cp COPYING.LGPLv2.1 ../media/
for lib in libavcodec libavformat libavutil; do
  mkdir -p "../media/$lib"
  cp "$lib"/*.h "../media/$lib"
done
