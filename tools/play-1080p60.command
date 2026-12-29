#!/bin/sh
# macOS development build: Full HD (1080p) rendering, 60 FPS frame cap, real-time speed.
# Built by tools/build_macos_1080p60.sh into build/game. The pinned macOS app
# (port/macos-baseline.json) is unchanged until this build is validated.
set -eu
cd "$(dirname "$0")/.."
# Spin on SPU job completions instead of parking after 256 spins (port/job_wait.cpp):
# a park per job adds a wake-up to each of ~65 waits per frame. Set before the
# JSON defaults below, which would otherwise enable the park.
export MOTORSTORM_JOB_EVENT_WAIT="${MOTORSTORM_JOB_EVENT_WAIT:-0}"
# Promote Havok physics PPU workers onto P-cores while keeping SPURS workers
# at QoS 25 (avoiding P-core oversubscription against Main + Render).
export PS3_WORKER_QOS_CRITICAL="${PS3_WORKER_QOS_CRITICAL:-havok}"
# Wake only the SPURS worker given work, not all five: a wake-all made every
# worker queue on the scheduler lock (race start 41 -> 43 FPS).
export SPURS_TARGETED_WAKE="${SPURS_TARGETED_WAKE:-1}"
# Ctrl+C in the terminal ends the game at once, even when it hangs: SDL would
# otherwise turn SIGINT into a quit event the game never reads.
export SDL_NO_SIGNAL_HANDLERS="${SDL_NO_SIGNAL_HANDLERS:-1}"
launch_env=$(python3 - <<'EOF'
import json, os, shlex
defaults = json.load(open('port/macos-launch.json'))
defaults["PS3RECOMP_MSL_CACHE"] = os.path.expanduser(
    "~/Library/Caches/MotorStormRecomp/msl-translation-cache"
)
for k, v in defaults.items():
    default = v.replace("${ROOT}", os.getcwd())
    if k in ("MOTORSTORM_NATIVE_JOBS", "PS3RECOMP_MSL_CACHE"):
        value = os.environ.get(k, default)
    else:
        value = os.environ.get(k) or default
    print(f"export {k}={shlex.quote(value)}")
EOF
) || {
    echo "error: could not load port/macos-launch.json launch defaults" >&2
    exit 1
}
eval "$launch_env"
# Internal render resolution: unset lets the persisted View -> Render Resolution
# menu setting apply (default Full HD 1920x1080 = 1.5x; HD = 1; QHD = 2; 4K = 3).
# Setting PS3RECOMP_METAL_RES_SCALE explicitly overrides the saved preset.
if [ -n "${PS3RECOMP_METAL_RES_SCALE:-}" ]; then
    export PS3RECOMP_METAL_RES_SCALE
fi
# PS3_TEX_MIP_BIAS overrides the saved Texture LOD Bias and legacy PS3_LOD_BIAS.
# Use auto or a decimal in [-1, 0]. Try -0.25 for sharper mipmapped scene textures.
# Anisotropic filtering: unset lets the persisted View -> Anisotropic Filtering
# menu setting apply (default 8x). Explicit PS3_ANISO=... still overrides.
if [ -n "${PS3_ANISO:-}" ]; then
    export PS3_ANISO
fi
# Target frame rate: unset lets the persisted View -> Frame Rate menu setting
# apply (default 60 FPS = 119.88 Hz / 2 vblanks; 30-240 FPS, Match Display, Unlimited).
# Explicit MOTORSTORM_VBLANK_HZ / MOTORSTORM_FRAME_VBLANKS still override.
if [ -n "${MOTORSTORM_VBLANK_HZ:-}" ]; then
    export MOTORSTORM_VBLANK_HZ
fi
if [ -n "${MOTORSTORM_FRAME_VBLANKS:-}" ]; then
    export MOTORSTORM_FRAME_VBLANKS
fi
# Serve the per-frame auto-exposure readback from the previous frame instead of draining the GPU.
export RSX_ENGINE_ASYNC_READBACK="${RSX_ENGINE_ASYNC_READBACK:-1}"
# Also the 2048x2048 surface and the 4096x4096 track-deformation (rut) map the
# game reads row by row; the 4096 map's written area is pushed at present (B15).
export RSX_ENGINE_ASYNC_READBACK_SIZES="${RSX_ENGINE_ASYNC_READBACK_SIZES:-2048x2048,4096x4096}"
# B15 (#80): keep the draws that update the rut map (they sample the map they
# write). Needs the 4096x4096 async size above; =0 restores dropping them.
export RSX_B8_SURFACE_FEEDBACK="${RSX_B8_SURFACE_FEEDBACK:-1}"
# Runtime options validated on iOS (former port/ios/runtime-options.json). CELL_SYNC_MUTEX_SPIN:
# Havok's job-queue lock is contended by both Havok threads; spinning instead of
# parking cut the physics wait from ~8 to ~4 ms per frame (race start 29 -> 39 FPS).
# SPU_LOCKLINE_HOST=1: use os_unfair_lock on PPU/SPU atomic-line locks so
# tight GETLLAR spin loops (Havok SPU ticket locks) donate priority and never
# starve lock holders or QoS-33 Havok PPU workers.
# MOTORSTORM_COUNTING_SPIN: the Havok threads poll their shared job counter before
# parking; each handoff paid a kernel wake-up (race start 42.5 -> 45 FPS).
for kv in RSX_VERTEX_TOPOLOGY_CACHE=1 RSX_METAL_DIRECT_VERTEX_SNAPSHOT=1 SPU_LOCKLINE_HOST=1 \
          SPU_LOCKLINE_STRIPES=64 SPU_LEAN_DISPATCH=1 SPU_ASYNC_REUSE=1 CELL_SYNC_MUTEX_PARK=1 \
          MOTORSTORM_COUNTING_WAIT=1 MOTORSTORM_SPU_PIPELINE=2 MOTORSTORM_WWS_CHAIN=7 \
          MOTORSTORM_JOB_SCOPES=0 MOTORSTORM_JOB_CHAIN=0 PS3_AUDIO_OUTPUT_QOS=1 \
          MOTORSTORM_AUDIO_MERGE=5 MOTORSTORM_AUDIO_BLOCK=1 MOTORSTORM_AUDIO_FILTER=1 \
          MOTORSTORM_JOB_MERGE=1 MOTORSTORM_NATIVE_GEOMETRY=1 MOTORSTORM_PPU_LOCALS=1 \
          RSX_METAL_ASYNC_ENCODE=1 RSX_VP_METADATA_CACHE=1 RSX_VERTEX_REMAP_CACHE=1 \
          RSX_GPU_VERTEX_GATHER=1 CELL_SYNC_MUTEX_SPIN=20000 MOTORSTORM_COUNTING_SPIN=20000; do
    eval "[ -n \"\${${kv%%=*}:-}\" ] || export $kv"
done
mkdir -p logs
if [ -n "$PS3RECOMP_MSL_CACHE" ]; then
    mkdir -p -- "$PS3RECOMP_MSL_CACHE"
fi
# Each run keeps its own dated log; logs/play.log links to the newest.
play_log="${MOTORSTORM_LOG:-}"
if [ -z "$play_log" ]; then
    play_log="logs/play-$(date +%Y-%m-%d_%H-%M-%S).log"
    ln -sfn "${play_log#logs/}" logs/play.log
fi
printf 'MotorStorm Full HD 1080p/60 development build. Output: %s\n' "$play_log"
exec "${MOTORSTORM_BIN:-./build/game/MotorStormRecomp}" ./game/PS3_GAME/USRDIR/EBOOT.elf > "$play_log" 2>&1
