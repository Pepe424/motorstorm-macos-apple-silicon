#!/bin/sh
# Builds the offline texture upscaler (#469). usage: build.sh [output binary]
set -eu
cd "$(dirname "$0")/../.."
out=${1:-build/texture_pack/TextureUpscale}
rt=vendor/ps3recomp
mkdir -p "$(dirname "$out")"
xcrun clang -std=gnu17 -O2 -I"$rt/include" -I"$rt/libs/video" \
    -c "$rt/libs/video/rsx_texture_layout.c" -o "$out.layout.o"
xcrun clang -std=gnu17 -O2 -Wall -Wextra -I"$rt/third_party/bcdec" -c tools/texture_pack/bc7_alpha.c -o "$out.bc7.o"
xcrun swiftc -O -parse-as-library -import-objc-header tools/texture_pack/Bridge.h \
    -Xcc -I"$rt/include" -Xcc -I"$rt/libs/video" -Xcc -I"$rt/third_party/bcdec" \
    tools/texture_pack/TextureUpscale.swift "$out.layout.o" "$out.bc7.o" -late -o "$out"
rm -f "$out.layout.o" "$out.bc7.o"
