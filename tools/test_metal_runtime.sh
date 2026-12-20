#!/bin/sh
# Metal GPU tests registered in the runtime CMake: point size (#81) and the
# translated shadow comparison and B5 particle shaders. Needs glslang and spirv-cross, like test_shader_msl.
# A test that prints SKIP (no Metal device) fails this runner: a skip is not a pass.
set -eu
cd "$(dirname "$0")/.."
b=build/test-shader-msl
mkdir -p "$b"
{ cmake -S vendor/ps3recomp -B "$b" -G Ninja -DPS3RECOMP_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug &&
  cmake --build "$b" --target test_metal_point_size test_shadow_compare_metal test_metal_particle; } >"$b/runner-build.log" 2>&1 ||
    { tail -20 "$b/runner-build.log"; exit 1; }
status=0
for t in test_metal_point_size test_shadow_compare_metal test_metal_particle; do
    if out=$("$b/$t" 2>&1); then
        printf '%s\n' "$out" | tail -3
        case $out in *SKIP*) echo "SKIP $t is not a pass"; status=1;; esac
    else
        echo "FAIL $t (exit $?)"
        printf '%s\n' "$out" | tail -20
        status=1
    fi
done
exit "$status"
