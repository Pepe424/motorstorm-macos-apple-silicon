#!/bin/sh
# Metal GPU tests registered in the runtime CMake: point size (#81) and the
# translated shadow comparison. Needs glslang and spirv-cross, like test_shader_msl.
set -eu
cd "$(dirname "$0")/.."
b=build/test-shader-msl
cmake -S vendor/ps3recomp -B "$b" -G Ninja -DPS3RECOMP_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$b" --target test_metal_point_size test_shadow_compare_metal >/dev/null
"$b/test_metal_point_size"
"$b/test_shadow_compare_metal"
