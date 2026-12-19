#!/bin/sh
# Metal GPU tests registered in the runtime CMake: point size (#81) and the
# translated shadow comparison. Needs glslang and spirv-cross, like test_shader_msl.
# A test that prints SKIP (no Metal device) fails this runner: a skip is not a pass.
set -eu
cd "$(dirname "$0")/.."
b=build/test-shader-msl
mkdir -p "$b"
{ cmake -S vendor/ps3recomp -B "$b" -G Ninja -DPS3RECOMP_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug &&
  cmake --build "$b" --target test_metal_point_size test_shadow_compare_metal; } >"$b/runner-build.log" 2>&1 ||
    { tail -20 "$b/runner-build.log"; exit 1; }
for t in test_metal_point_size test_shadow_compare_metal; do
    out=$("$b/$t" 2>&1) || { printf '%s\n' "$out" | tail -20; exit 1; }
    printf '%s\n' "$out" | tail -3
    case $out in *SKIP*) echo "SKIP $t is not a pass"; exit 1;; esac
done
