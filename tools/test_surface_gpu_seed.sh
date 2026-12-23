#!/bin/sh
# B8 seed on the GPU, through the Metal backend. Built in the runtime CMake:
# the backend's encode path reaches the shader translator (#36 B twin tap).
set -eu
cd "$(dirname "$0")/.."
b=build/test-shader-msl
cmake -S vendor/ps3recomp -B "$b" -G Ninja -DPS3RECOMP_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$b" --target test_metal_b8_seed >/dev/null
"$b/test_metal_b8_seed"
