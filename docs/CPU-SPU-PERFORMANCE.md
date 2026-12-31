# CPU, SPU and render-thread performance

Measured lessons from making MotorStorm's PPU, SPU/SPURS and RSX render thread
fast on Apple Silicon (M1 Max dev Mac). Runtime paths are relative to
`vendor/ps3recomp`. Numbers come from `MACOS-SUMMARY.md`, commit messages and
source comments; each says what it measured. Where a change shipped without an
isolated measurement, that is stated.

## 1. Where the time goes

| Scenario | Limit | Evidence |
|---|---|---|
| 720p Unlimited (`bench.sh cpu`) | render thread, then main PPU | `MACOS-SUMMARY.md` current numbers |
| 1080p/1440p | render thread (FIFO decode + draw translation + Metal encode) at 100%, main PPU ~50% | `sample`: 472/477 render-thread samples busy (4.11) |
| 4K max | GPU 91-100% busy | `PS3RECOMP_METAL_GPU_TIME=1` |

Earlier main-thread profile at 720p Unlimited (~15 ms frames): ~23% waiting
(Havok `sys_cond_wait` at lr `0x00A8B330`; SPU job-wait spin `func_00CF7358`
15%), SPU workers ~20% busy, Havok PPU threads ~12% busy (spinning in
`cellSyncMutexLock`). Hot guest functions: `func_00D18624` 2.4% (the game's
AltiVec memcpy), `func_00079CBC` 1.7%, `func_00A2ECAC` 1.6% (VMX math).

## 2. RSX render thread

### 4.12: FIFO decode vs draw translation/encode (M0, M0b, M5a)

The plan was to split the render thread into a FIFO-decode thread and a
draw-translation/encode thread. Profiling first (M0/M0b) showed:

- Pure FIFO parse is only **9.8%** of render-thread active time, below the 10%
  gate set for the split.
- Main PPU **11.04 ms/frame** and Metal GPU **9.89 ms/frame** cap the remaining
  1080p headroom, so a split would not raise FPS.

Decision (Option A): the split (Boundary B, M1-M4) and Mode 2 (M5b-d) are on
hold. What landed:

- **M5a**: single-owner draw pre-work extraction into `libs/video/rsx_prework.{h,c}`
  (the draw accumulator: batches, vertex references, restart cuts, packed
  vertices, topology-cache hits, dirty bits), tested by `tools/test_rsx_prework.sh`.
- Four mode-0 thread/fence fixes: nil-fence overwrite and atomic
  `s_eng_encoding_failed` (#89), `s_report_data` sync (#90),
  `gcm_note_spu_put` lock and wake order (#91), `display_buffers` /
  `last_flip_buffer` sync (#92).
- Warm A/B: `bench.sh cpu` 78.78 FPS (78.95/78.60) vs 75.03 (74.89/75.17);
  `bench.sh 4k` 65.16 vs 62.77/63.94; `tools/perf/multi_race.py 6` passed.

Lesson for porters: measure the parse/translate split before threading a
GPU front end. In MotorStorm the cost is per-draw translation and encode, not
command parsing.

### 4.11: per-draw reuse

The render thread at 100% limits races, so the work per draw must shrink.
4.11 per-draw reuse (runtime `4b87fb9f`) and FIFO walker fast paths with the
engine on (runtime `84992030`) shipped on 2026-12-13 together with other
changes; they were not benchmarked in isolation. Related caches enabled in
`tools/play-1080p60.command`: `RSX_VP_METADATA_CACHE`, `RSX_VERTEX_REMAP_CACHE`,
`RSX_VERTEX_TOPOLOGY_CACHE`, `RSX_GPU_VERTEX_GATHER`, `RSX_METAL_ASYNC_ENCODE`.
4.11 remains open in `MACOS-TODO.md`.

## 3. SPU, SPURS and lockline coherency

### Lockline coherency (`runtime/spu/spu_coherency.c`)

PPU stores must invalidate SPU reservations (`GETLLAR`/`PUTLLC`) on the same
128-byte line. The design:

- One bit per 128-byte line, published as `g_spu_coh_bits`
  (`spu_coh_bitmap.h`). Every PPU store does an **unlocked** bitmap test; only
  stores to reserved lines take a lock. `spu_coh_reserve` must publish the
  bitmap: a NULL pointer silently disables SPU reservations.
- Address-striped lists of reserving contexts. Transactions hold only the
  affected stripes; moving a reservation holds both stripes in ascending order.
  `SPU_LOCKLINE_STRIPES=64` lets unrelated lines progress together.
- `SPU_LOCKLINE_HOST=1` uses `os_unfair_lock` for atomic-line locks so tight
  `GETLLAR` spin loops (Havok SPU ticket locks) donate priority instead of
  starving lock holders or QoS-33 Havok PPU workers.
- `SPU_LOCKLINE_SPIN=N` (default 64, macOS) tries each of those host locks up to
  N times before parking; 0 parks at once. N is digits only and is clamped to
  1024; any other text is reported on stderr and means 64. `bench.sh cpu` on the
  screening build (an earlier binary, see the SPURS handoff section below), 64
  against 0: 114.67 vs 110.47 FPS, p95 11.60 vs 12.48 ms (two pairs, both
  positive). 16 gained 3.4 FPS in its own two pairs; 16 and 64 were not compared
  directly. The synthetic lock fixture shows the opposite: 64 and 256 are 2 to 4
  times slower than parking there, so do not tune this from the fixture (#51).
- `SPU_GETLLAR_FAST=0` turns off the lock-free re-issued `GETLLAR` (default on,
  macOS): while the reservation is live, up to 64 repeats in a row are served
  from its snapshot. Not benchmarked yet (#52).
- `SPU_GETLLAR_WAIT=0` turns off the wait inside that path (default on, macOS
  14.4+): after 8 repeats the SPU polls its own `resv_valid` for ~45 us without
  the lock, then parks on it for at most 50 us. A coherent write wakes it, and
  a timeout reads memory again (~110 us in total). Off, it takes the lock after 64 repeats. Not
  benchmarked in the game yet (#52).
- `PS3_SPU_OVERLAY_CACHE=0` turns off the per-overlay PC table that serves
  indirect branches into a streamed WWS job module (default on, macOS). Every
  branch still rechecks the module header in local store, and any unusual state
  or resolver diagnostic uses the full resolver. Tests and microbenchmark:
  `tools/test_spu_overlay_cache.sh [bench]`. Not benchmarked in the game yet (#51).
- `-DMOTORSTORM_SPU_BI_FUSION=ON` (CMake, default off, macOS) turns proven
  constant-target `bi` branches into guarded direct transfers: 49 of 64 sites in
  e1540, 8 of 26 in e1CD90 and 51 of 64 in e12230. The other constant sites have
  a guest call in the source or target block. e1CD90 and e12230 are not
  benchmarked in the game yet (#51).
- `MOTORSTORM_SPU_4BE0_FZ=0` turns off `FPCR.FZ` in the native e1540 4BE0/4CC4
  loop (default on, macOS). Off, bones with tiny or -0 inputs run the lifted
  code. Replay: 16.02 -> 12.32 us/job, bit-exact; no proven FPS gain (#51).
- `SPU_HOST_WAIT_ULOCK=0` returns parked PPU word waits (`cellSyncMutexLock`,
  the Havok counting semaphore) to the condition variable. The default on macOS
  14.4+ is `os_sync_wait_on_address`, woken by SPU `PUTLLC` as well as PPU
  commits. Not benchmarked yet (#52).

History: an upstream merge had dropped the MotorStorm SPU/SPURS work (native
SPURS mutex/cond, lock-free `spurs_policy`, striped locklines), and
`pthread_rwlock` contention cost ~4 FPS. Restoring it gave 59.5 FPS at the
1440p 60 cap (no PGO).

### SPURS handoff without the scheduler lock

`libs/spurs/cellSpurs.c`: each policy-module slot has its own `handoff_lock`
and a latched state (`IDLE`, `WORK`, `STOP`). The coordinator publishes a
whole admission pass, then signals slots; a worker takes its assignment
without reacquiring the instance lock that the coordinator and completing
workers also need. Latching under the condition-variable mutex means work or
shutdown can arrive before the worker parks without being lost
(`spurs_slot_signal`, `spurs_slot_take`). Shipped in runtime `7ab974fd`, not
measured in isolation. `SPURS_TARGETED_WAKE=1` wakes only the worker given work,
not all five (race start 41 -> 43 FPS).
With targeted wake and inline admission (`SPURS_INLINE_ADMIT=1`, the default), a
finishing worker admits the next work under the instance lock, unlocks once, then
signals the chosen workers without relocking. With `SPURS_INLINE_ADMIT=0`, or
while stopping, it wakes the coordinator under the lock instead.

These `bench.sh cpu` numbers come from the screening build: an earlier binary
that still had the since-removed `SPURS_SIGNAL_RELOCK` and `SPURS_LOCK_SPIN`
switches. The final code has not been benchmarked yet (#51).

- `SPURS_SIGNAL_RELOCK=0` (now the only behavior) against the old relock: 112.47
  vs 110.56 FPS, p95 11.69 vs 12.50 ms (two pairs, both positive).
- `SPURS_SIGNAL_RELOCK=0` with `SPU_LOCKLINE_SPIN=64`, against the build before
  both: 114.10 vs 109.49 FPS over four pairs (three wins, one loss of 0.90). In
  one trace each, Havok mutex wait was 0.079 vs 0.262 ms per frame.
- A spin of 64 on the instance lock itself was flat (-0.03 FPS) and was removed.

### SPU glue fast paths

`runtime/spu/spu_channels.c` is the SPU channel and indirect-branch glue.
Fast paths there shipped with GPU lossless compression in runtime `4a4978a3`
(2026-12-13). Combined result of that runtime: `bench.sh cpu` 87.2 FPS
(87.11/87.27, macOS 15) vs 86.0 for runtime `70a2906b`; not isolated.

### Waiting: spin beats park

- SPU job completion: spinning beat parking (parking: 20 vs 2-5 long frames).
  `MOTORSTORM_JOB_EVENT_WAIT=0` keeps spinning instead of parking after 256
  spins (`port/job_wait.cpp`); a park adds a wake-up to each of ~65 waits per
  frame.
- Havok job-queue lock: `CELL_SYNC_MUTEX_SPIN` cut the physics wait from ~8 to
  ~4 ms/frame (race start 29 -> 39 FPS).
- Havok shared job counter: `MOTORSTORM_COUNTING_SPIN` polls before parking
  (race start 42.5 -> 45 FPS).
- `PS3_WORKER_QOS_CRITICAL=havok` puts Havok PPU workers on P-cores while SPURS
  workers stay at QoS 25, avoiding oversubscription against main and render.

## 4. PPU code generation

### 4.4: native copy for the game's AltiVec memcpy

`func_00D18624` (head bytes, `lvx`/`vperm`/`stvx` blocks, tail bytes) was
~2.4% of main-thread samples. `MOTORSTORM_NATIVE_COPY` (`tools/patch_native_copy.py`,
hash-pinned) runs non-overlapping, non-wrapping copies as one `memcpy` with the
same GPU read-sync / dirty-page invalidation and the same final `r3`; overlaps
run the lifted body. `tools/test_native_copy.py`: 18,432 cases (10,972
native), memory, `r3` and ABI-preserved registers match; host copy 4-12x
faster.

### 4.5: `vperm` via NEON

The PPU lifter emits `ppu_vperm()` (`vqtbl2q_u8`) instead of a scalar byte loop
(4,672 call sites). Re-lift check: all 98 generated files identical to the
previous lift after mapping the calls back. `tools/test_ppu_vperm.py`: NEON and
portable paths, every index byte, aliasing; 80,000 cases each.

4.4 + 4.5 + a PGO retrain: `bench.sh cpu` 75.3 -> 78.4 FPS (two interleaved
runs each); 4K unchanged within noise (GPU-bound).

Other generated-code options in `tools/build_macos_1080p60.sh`:
`MOTORSTORM_NEON_VMX`, `MOTORSTORM_PPU_LOCALS`, `MOTORSTORM_SPU_SHUFB_NEON`,
`MOTORSTORM_SPU_LS_NEON`, `MOTORSTORM_MACOS_HOT_THINLTO`,
`MOTORSTORM_MACOS_JOB_CALL_MERGE`. Always-inline PPU memory accessors live in
`ppu_recomp.h` (out-of-line `vm_*_mm` accessors had cost ~7%).

macOS builds with `MOTORSTORM_PPU_LOCALS_ALL=ON` default to `live` writebacks.
Configure with `-DMOTORSTORM_PPU_LOCALS_MODE=conservative` to opt out.

### LLVM PGO

```sh
BUILD_DIR=build/pgo-gen EXTRA_FLAGS="-mcpu=apple-m1 -fprofile-instr-generate -DMOTORSTORM_PGO_GEN=1" \
  sh tools/build_macos_1080p60.sh
# run a CPU-bound 720p race with LLVM_PROFILE_FILE=/path/%p.profraw; SIGTERM flushes (port/cli_main.cpp)
xcrun llvm-profdata merge -o pgo.profdata /path/*.profraw
BUILD_DIR=build/pgo PGO_PROFILE=$PWD/pgo.profdata sh tools/build_macos_1080p60.sh
codesign --force --sign - build/pgo/MotorStormRecomp
```

Train on the CPU-bound scene you want faster (720p, Unlimited, a real race).
Rebuild cleanly after an Xcode/macOS update: old LTO objects from macOS 15
failed to link under Xcode 27.3.

## 5. Benchmark methodology

- `tools/perf/bench.sh NAME 4k|cpu [BINARY] [KEY=VAL..]` runs
  `tools/perf/run_race.py`: Bike on The Grizzly, a virtual controller, race HUD
  verified by OCR, `--start-after 140` (~40 s into the race), 20 s window,
  1280x720 window, Unlimited (`MOTORSTORM_VBLANK_HZ=240`), started minimized.
  `4k` = render scale 3, native MSAA, 4096 shadows, 16x aniso, FXAA. `cpu` =
  720p render, extras off (the CPU ceiling).
- Alternate A/B/A/B, at least two runs each, on an idle machine (check
  `uptime`; load average below 12), never during or right after a build.
  Discard disturbed runs and say why.
- Prefer GPU time per frame from `xctrace` (`tools/perf/perframe2.py`,
  `tools/perf/gaps.py`) over FPS when comparing GPU changes.
- CPU blockers: `PS3_FTRACE=1:<sec>:<file>` with `PS3_FTRACE_TRIGGER=<file>`
  and `PS3_FTRACE_MIN_US=200` (0 halves FPS), analysed by
  `tools/perf/frame_blockers.py`; span kinds are in
  `include/ps3emu/ps3_ftrace.h`. `tools/perf/thread_self.py <sample> run_guest`
  profiles the main game thread.
- Correctness after a performance change: race to the HUD, menus, an overboost
  wreck, Quit Race, a second race (`tools/perf/multi_race.py`).
- A probe or bisect is evidence, not proof of a single-line cause.
