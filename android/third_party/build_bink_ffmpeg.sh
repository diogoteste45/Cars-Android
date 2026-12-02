#!/usr/bin/env bash
set -euo pipefail
ndk=$(realpath "$1")
prefix=$(realpath -m "$2")
src=$(realpath -m "$3")
bin="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin"
commit=3a0867c2bfda4a4d4309ca1a8cbdc6175e67f587
git init "$src"
git -C "$src" remote add origin https://github.com/FFmpeg/FFmpeg.git
git -C "$src" fetch --depth=1 origin "$commit"
git -C "$src" checkout --detach FETCH_HEAD
test "$(git -C "$src" rev-parse HEAD)" = "$commit"
cd "$src"
./configure --prefix="$prefix" --target-os=android --arch=aarch64 --enable-cross-compile \
  --cc="$bin/aarch64-linux-android30-clang" --cxx="$bin/aarch64-linux-android30-clang++" \
  --ar="$bin/llvm-ar" --nm="$bin/llvm-nm" --ranlib="$bin/llvm-ranlib" --strip="$bin/llvm-strip" \
  --enable-shared --disable-static --enable-pic --disable-programs --disable-doc \
  --disable-autodetect --disable-network --disable-everything --disable-avdevice --disable-avfilter \
  --disable-postproc --enable-avcodec --enable-avformat --enable-avutil --enable-swscale --enable-swresample \
  --enable-demuxer=bink --enable-decoder=bink,binkaudio_rdft,binkaudio_dct --enable-protocol=file \
  --extra-ldflags="-Wl,-z,max-page-size=16384"
make -j2
make install
for name in avformat avcodec avutil swscale swresample; do
  # Android requires unversioned .so file names and DT_NEEDED entries.
  "$bin/llvm-readelf" -d "$prefix/lib/lib$name.so" | grep -F "Library soname: [lib$name.so]"
  cp -L "$prefix/lib/lib$name.so" "$prefix/lib/.lib$name.tmp"
  rm -f "$prefix/lib/lib$name.so"
  mv "$prefix/lib/.lib$name.tmp" "$prefix/lib/lib$name.so"
done
cp COPYING.LGPLv2.1 "$prefix/"
printf '%s\n' "FFmpeg LGPL 2.1+: https://github.com/FFmpeg/FFmpeg/tree/$commit" \
  "Exact build recipe: android/third_party/build_bink_ffmpeg.sh in Cars-Android." \
  "Shared unmodified FFmpeg libraries; user can replace them with ABI-compatible builds." > "$prefix/FFMPEG-SOURCE.txt"
