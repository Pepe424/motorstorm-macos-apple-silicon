#!/bin/sh
# Metal GPU tests registered in the runtime CMake: point size (#81), the fog
# factor (#634) and the translated shadow comparison; under Metal API validation in assert mode,
# the B5 particle shaders, 2x MSAA twins (#180), the twin tap (#36 B)
# the boot pre-warm cache scan (#96), and texture dumps and BC7 packs (#469).
# Needs glslang and spirv-cross, like test_shader_msl.
# A test that prints SKIP (no Metal device) or NOT TESTED fails this runner: neither is a pass.
set -eu
cd "$(dirname "$0")/.."
b=build/test-shader-msl
plain="test_metal_point_size test_metal_fog test_shadow_compare_metal"
validated="test_metal_particle test_metal_msaa_samples test_metal_plain_taps test_metal_ms_tap test_metal_msl_prewarm test_metal_hd_textures"
mkdir -p "$b"
{ cmake -S vendor/ps3recomp -B "$b" -G Ninja -DPS3RECOMP_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug &&
  cmake --build "$b" --target $plain $validated; } >"$b/runner-build.log" 2>&1 ||
    { tail -20 "$b/runner-build.log"; exit 1; }
status=0
for t in $plain $validated; do
    case " $validated " in *" $t "*) v=1;; *) v=0;; esac
    if out=$(MTL_DEBUG_LAYER=$v MTL_DEBUG_LAYER_ERROR_MODE=assert "$b/$t" 2>&1); then
        printf '%s\n' "$out" | tail -3
        case $out in *SKIP*|*"NOT TESTED"*) echo "SKIP or NOT TESTED in $t is not a pass"; status=1;; esac
    else
        echo "FAIL $t (exit $?)"
        printf '%s\n' "$out" | tail -20
        status=1
    fi
done
exit "$status"
