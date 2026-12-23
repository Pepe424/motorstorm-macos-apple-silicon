#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
# The two backend tests build in the runtime CMake (-O2, -ffp-contract=off,
# PS3_PASSIVE_METRICS=1): the encode path reaches the shader translator (#36 B).
b=build/test-shader-msl
cmake -S vendor/ps3recomp -B "$b" -G Ninja -DPS3RECOMP_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$b" --target test_metal_vertex_snapshot test_metal_shared_stage >/dev/null
for test in test_metal_vertex_snapshot test_metal_shared_stage; do
  "$b/$test"
done
xcrun clang -O2 -UNDEBUG -fobjc-arc -ffp-contract=off \
  -Ivendor/ps3recomp/include -Ivendor/ps3recomp/libs/video \
  vendor/ps3recomp/libs/video/tests/test_metal_vertex_packed.m \
  vendor/ps3recomp/libs/video/rsx_vertex_packed.c \
  vendor/ps3recomp/libs/video/rsx_vertex_compact.c \
  vendor/ps3recomp/libs/video/rsx_dispatch.c \
  -framework Metal -framework Foundation -o "$test_dir/formats"
"$test_dir/formats"
