#!/bin/zsh
# usage: bench.sh NAME [4k|cpu] [BINARY] [extra KEY=VAL...]
# 4k : 720p window, 4K render, MSAA + 4096 shadows + 16x aniso + FXAA, Unlimited.
# cpu: same window, 720p render, GPU extras off (CPU ceiling).
# The window starts minimized (BENCH_WINDOW=min); BENCH_WINDOW=0 shows it.
# The timed window opens at race clock 60 s (#184); BENCH_MAX_RACE_START=110 allows late-start saves.
here=${0:A:h}; root=${here:h:h}
n=$1; mode=${2:-4k}; bin=${${3:-$root/build/pgo/MotorStormRecomp}:A}; shift $(( $# < 3 ? $# : 3 ))
out=${PERF_OUT:-$HOME/Developer/motorstorm-work/bench}; mkdir -p $out; cd $out; rm -rf b-$n
if [[ $mode == 4k ]]; then s=(--res-scale 3 --extra-env RSX_METAL_NATIVE_MSAA=1 --extra-env PS3_SHADOW_SCALE=4 --extra-env PS3_ANISO=16 --extra-env PS3_AA=1)
else s=(--res-scale 1 --extra-env RSX_METAL_NATIVE_MSAA=0 --extra-env PS3_SHADOW_SCALE=1 --extra-env PS3_ANISO=1 --extra-env PS3_AA=0); fi
ex=(); for kv in "$@"; do ex+=(--extra-env $kv); done
python3 $here/run_race.py --out b-$n --binary $bin --duration 20 --start-after 140 --window-at-clock 60 ${BENCH_MAX_RACE_START:+--max-race-start} $BENCH_MAX_RACE_START $s --extra-env PS3RECOMP_METAL_WINDOW=1280x720 --extra-env MOTORSTORM_VBLANK_HZ=240 --extra-env PS3RECOMP_METAL_GPU_TIME=1 --extra-env PS3RECOMP_METAL_BACKGROUND=${BENCH_WINDOW:-min} --extra-env PS3_VSYNC=0 $ex 2>&1 | tail -1; rc=$pipestatus[1]  # fail closed: tail would hide run_race's exit
echo "  gpu busy: $(grep 'gpu time' b-$n/native.log | tail -8 | sed 's/.*busy=\([0-9]*\)%.*/\1/' | tr '\n' ' ')"
exit $rc
