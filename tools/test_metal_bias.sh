#!/bin/sh
# Depth slope bias through the Metal backend, built in the runtime CMake: the
# backend's encode path reaches the shader translator (#36 B twin tap).
set -eu
cd "$(dirname "$0")/.."
b=build/test-shader-msl
cmake -S vendor/ps3recomp -B "$b" -G Ninja -DPS3RECOMP_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$b" --target test_metal_depth_bias >/dev/null
"$b/test_metal_depth_bias"
