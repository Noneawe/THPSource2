#!/bin/sh
# FFmpeg with the Bink demuxer and decoders only (LGPL), for the two ABIs, into ../.tools/android/jniLibs.
# usage: build-ffmpeg.sh <ffmpeg-8.0 source directory> [ndk directory]
set -e
SRC=$(realpath "$1")
N=${2:-$HOME/Android/Sdk/ndk/27.2.12479018}/toolchains/llvm/prebuilt/linux-x86_64/bin
T=$(realpath "$(dirname "$0")/..")/.tools/android
for abi in x86_64 arm64-v8a; do
    if [ $abi = x86_64 ]; then arch=x86_64; t=x86_64-linux-android28; extra=--disable-x86asm; else arch=aarch64; t=aarch64-linux-android28; extra=; fi
    mkdir -p "$T/ffmpeg/$abi/obj" "$T/jniLibs/$abi"
    (cd "$T/ffmpeg/$abi/obj" && "$SRC/configure" --prefix="$T/ffmpeg/$abi/out" --arch=$arch --target-os=android --enable-cross-compile \
        --cc="$N/$t-clang" --cxx="$N/$t-clang++" --nm="$N/llvm-nm" --ar="$N/llvm-ar" --ranlib="$N/llvm-ranlib" --strip="$N/llvm-strip" $extra \
        --enable-shared --disable-static --disable-autodetect --disable-programs --disable-doc --disable-network --disable-avdevice \
        --disable-avfilter --disable-swscale --disable-everything --enable-demuxer=bink --enable-decoder=bink,binkaudio_rdft,binkaudio_dct \
        --enable-protocol=file --extra-ldflags=-Wl,-z,max-page-size=16384 && make -j"$(nproc)" && make install)
    cp "$T/ffmpeg/$abi/out/lib/"*.so "$T/jniLibs/$abi/"
done
