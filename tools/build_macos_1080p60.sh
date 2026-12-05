#!/bin/sh
# Build the macOS 1080p/60 development runner into build/game.
# Needs vendor/ps3recomp at research/ps3recomp-commit.txt with
# patches/ps3recomp-local.patch applied, and game/ (see README).
set -eu
cd "$(dirname "$0")/.."
if [ ! -f port/recompiled/ppu_recomp.h ]; then
    sh tools/analyze_game.sh
    python3 tools/lift_motorstorm_audio.py
fi
cmake -S port -B build/game -G Ninja \
    -DPS3RECOMP_DIR="$PWD/vendor/ps3recomp" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DPS3RECOMP_FFMPEG_RUNTIME=ON \
    -DMOTORSTORM_CULL_SCOPE=ON -DMOTORSTORM_NEON_VMX=ON \
    "-DMOTORSTORM_NEON_VMX_UNITS=001;002;034;035;036;042;051;055;057;058;060;064;065;068;069;070;074;075;076;081;082;092" \
    -DMOTORSTORM_NEON_ARITHMETIC=ON -DMOTORSTORM_JOB_ARITHMETIC=ON \
    -DMOTORSTORM_INLINE_STORES=ON \
    "-DMOTORSTORM_INLINE_STORE_UNITS=083;065;091;082;092;063;075;089;064;060;070;000;055;002;076;056;081;062;069;068" \
    -DMOTORSTORM_SPU_THREAD_RTZ=ON -DMOTORSTORM_SPU_LS_NEON=ON -DMOTORSTORM_SPU_LS_DIAGNOSTICS=OFF \
    -DMOTORSTORM_PPU_LOCALS=ON -DMOTORSTORM_AUDIO_FILTER_NATIVE=ON -DMOTORSTORM_JOB_MERGE=ON \
    -DMOTORSTORM_NATIVE_GEOMETRY=ON -DMOTORSTORM_SPU_SHUFB_NEON=ON \
    -DCMAKE_PROJECT_MotorStormRecomp_INCLUDE="$PWD/tools/macos_runtime_options.cmake"
cmake --build build/game
