#!/bin/sh
# HLSL -> MSL translator + translation cache + boot pre-warm reader (B18, #83).
# Needs glslang and spirv-cross (brew install glslang spirv-cross).
set -eu
cd "$(dirname "$0")/.."
b=build/test-shader-msl
cmake -S vendor/ps3recomp -B "$b" -G Ninja -DPS3RECOMP_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$b" --target test_shader_msl >/dev/null
"$b/test_shader_msl"
