#!/bin/sh
# macOS development build: 1440p rendering, the 60 FPS frame cap, real-time game speed.
# Built by tools/build_macos_1080p60.sh into build/game. The pinned macOS app
# (port/macos-baseline.json) is unchanged until this build is validated.
set -eu
cd "$(dirname "$0")/.."
# Spin on SPU job completions instead of parking after 256 spins (port/job_wait.cpp):
# a park per job adds a wake-up to each of ~65 waits per frame. Set before the
# JSON defaults below, which would otherwise enable the park.
export MOTORSTORM_JOB_EVENT_WAIT="${MOTORSTORM_JOB_EVENT_WAIT:-0}"
# Wake only the SPURS worker given work, not all five: a wake-all made every
# worker queue on the scheduler lock (race start 41 -> 43 FPS).
export SPURS_TARGETED_WAKE="${SPURS_TARGETED_WAKE:-1}"
# Ctrl+C in the terminal ends the game at once, even when it hangs: SDL would
# otherwise turn SIGINT into a quit event the game never reads.
export SDL_NO_SIGNAL_HANDLERS="${SDL_NO_SIGNAL_HANDLERS:-1}"
eval "$(python3 - <<'EOF'
import json, os, shlex
for k, v in json.load(open('port/macos-launch.json')).items():
    print(f'export {k}={shlex.quote(os.environ.get(k) or v.replace("${ROOT}", os.getcwd()))}')
EOF
)"
# 2 = 2560x1440 from the 720p game (GPU cost measured equal to 1080p on an
# M1 Max); 1.5 = 1920x1080; 3 = 3840x2160.
export PS3RECOMP_METAL_RES_SCALE="${PS3RECOMP_METAL_RES_SCALE:-2}"
# The game waits two vblanks per frame (30 FPS). A 119.88 Hz guest vblank makes
# those two vblanks 1/60 s and releases frames on an 8.3 ms grid (smoother than
# one 59.94 Hz vblank). The game's fixed 33.3 ms timer step is rescaled to the
# real frame time, so game speed stays real-time (port/main.cpp motorstorm_fixed_delta).
export MOTORSTORM_VBLANK_HZ="${MOTORSTORM_VBLANK_HZ:-119.88}"
export MOTORSTORM_FRAME_VBLANKS="${MOTORSTORM_FRAME_VBLANKS:-2}"
# Serve the per-frame auto-exposure readback from the previous frame instead of draining the GPU.
export RSX_ENGINE_ASYNC_READBACK="${RSX_ENGINE_ASYNC_READBACK:-1}"
# Also the 2048x2048 surface the game reads row by row (likely the terrain/rut map).
export RSX_ENGINE_ASYNC_READBACK_SIZES="${RSX_ENGINE_ASYNC_READBACK_SIZES:-2048x2048}"
# Always English, and skip the boot screens: CROSS is tapped (choosing the
# preselected English and skipping the intro movie) until the main menu opens.
# MOTORSTORM_SHOW_INTRO=1 keeps the language screen and intro.
export PS3_LANG="${PS3_LANG:-en}"
if [ "${MOTORSTORM_SHOW_INTRO:-0}" != 1 ]; then
    export PAD_BOOT_CONFIRM_UNTIL="${PAD_BOOT_CONFIRM_UNTIL:-/gui/video/gui_}"
fi
# Runtime options validated on iOS (port/ios/runtime-options.json). CELL_SYNC_MUTEX_SPIN:
# Havok's job-queue lock is contended by both Havok threads; spinning instead of
# parking cut the physics wait from ~8 to ~4 ms per frame (race start 29 -> 39 FPS).
# SPU_LOCKLINE_HOST=0: spin on the PPU/SPU atomic-line locks rather than park in
# the kernel; Havok's job-queue line is contended (physics wait -0.8 ms, +1 FPS).
# MOTORSTORM_COUNTING_SPIN: the Havok threads poll their shared job counter before
# parking; each handoff paid a kernel wake-up (race start 42.5 -> 45 FPS).
for kv in RSX_VERTEX_TOPOLOGY_CACHE=1 RSX_METAL_DIRECT_VERTEX_SNAPSHOT=1 SPU_LOCKLINE_HOST=0 \
          SPU_LOCKLINE_STRIPES=64 SPU_LEAN_DISPATCH=1 SPU_ASYNC_REUSE=1 CELL_SYNC_MUTEX_PARK=1 \
          MOTORSTORM_COUNTING_WAIT=1 MOTORSTORM_SPU_PIPELINE=2 MOTORSTORM_WWS_CHAIN=7 \
          MOTORSTORM_JOB_SCOPES=0xf1 MOTORSTORM_JOB_CHAIN=0 PS3_AUDIO_OUTPUT_QOS=1 \
          MOTORSTORM_AUDIO_MERGE=5 MOTORSTORM_AUDIO_BLOCK=1 MOTORSTORM_AUDIO_FILTER=1 \
          MOTORSTORM_JOB_MERGE=1 MOTORSTORM_NATIVE_GEOMETRY=1 MOTORSTORM_PPU_LOCALS=1 \
          RSX_METAL_ASYNC_ENCODE=1 RSX_VP_METADATA_CACHE=1 RSX_VERTEX_REMAP_CACHE=1 \
          RSX_GPU_VERTEX_GATHER=1 CELL_SYNC_MUTEX_SPIN=20000 MOTORSTORM_COUNTING_SPIN=20000; do
    eval "[ -n \"\${${kv%%=*}:-}\" ] || export $kv"
done
mkdir -p logs logs/msl-translation-cache
play_log="${MOTORSTORM_LOG:-logs/play.log}"
printf 'MotorStorm 1440p/60 development build. Output: %s\n' "$play_log"
exec ./build/game/MotorStormRecomp ./game/PS3_GAME/USRDIR/EBOOT.elf > "$play_log" 2>&1
