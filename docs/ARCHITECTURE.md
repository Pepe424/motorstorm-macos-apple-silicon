# Architecture: MotorStorm on ps3recomp

How MotorStorm Complete Edition (BCES00006 v03.10) runs as a statically
recompiled native program. Written for porters targeting any OS or graphics API
(Windows, Linux, Vulkan, D3D12, Metal, iOS): everything below is engine
behaviour, not Apple-specific, unless marked **macOS**.

Every path, symbol and constant here was checked against this repository and
the runtime at `vendor/ps3recomp` (pinned upstream commit in
`research/ps3recomp-commit.txt` plus `patches/ps3recomp-local.patch`). Guest
addresses are for v03.10 only.

## 1. Build pipeline: from EBOOT to native code

```
game/PS3_GAME/USRDIR/EBOOT.elf  (your copy, never committed)
  |  sh tools/analyze_game.sh --macos
  |    ppu_loader.py, gen_imports.py, find_functions.py      -> research/ (local)
  |    ppu_lifter.py --code-end 0xdca5b4 --chunks 96          -> port/recompiled/ppu_recomp_NNN.cpp
  |    tools/patch_job_wait.py, tools/patch_frame_step.py     hooks into the lifted source
  |    tools/lift_motorstorm_jobs.py
  |      build_spu_workloads.py --title MotorStorm            -> port/spu/ (+ spu_workloads.c)
  |      tools/lift_policy.py        raw WWS policy missed by ELF-only SPU discovery
  |      WWS job overlays           -> port/spu/jobmods (opt-in MOTORSTORM_NATIVE_JOBS=1)
  |      tools/lift_motorstorm_audio.py  Multistream DSP overlays
  |      port/spu/motorstorm_spu.sha256  written after all SPU lifts succeed
  v
port/CMakeLists.txt  post-lift hooks applied into build/ copies, never in place:
    patch_detail_distance.py (unit 060), patch_fov.py (unit 035),
    patch_native_copy.py, patch_frame_step_scale.py, specialize_*.py
  v
build/game/MotorStormRecomp   (tools/build_macos_1080p60.sh, -mcpu=apple-m1, optional PGO)
```

- `port/recompiled/` and `port/spu/` are **generated and gitignored**. They are
  game-derived and must never be committed or shared.
- `port/main.cpp` is the host runner: guest VM, frame clock, timing hooks and
  macOS settings hooks. `port/cli_main.cpp` is the command-line entry
  (`SIGTERM` flushes PGO profiles).
- `--code-end 0xdca5b4` is the end of the last executable section, including
  import stubs, for v03.10 (`tools/analyze_game.sh`).

### Hash-guarded patching

Every tool that edits lifted code first locates one exact function and checks a
SHA-256 of its body, then inserts at a single unique anchor. A different game
version or a lifter change fails loudly instead of patching the wrong code.
Examples: `tools/patch_fov.py` (`func_0027AE30`), `tools/patch_detail_distance.py`
(`func_00736638`, `func_00737258`), `tools/patch_frame_step.py`
(`func_006F5808`, `func_00412D6C`).

### SPU lift compatibility (`tools/spu_lift_compat.py`)

The runtime moved to upstream ps3recomp `e85647a3`, whose SPU lifter output
differs mechanically from the older form (`749182ee`) the hash guards were
written against: call brackets publish `ctx->drain_ret_pc`, tail branches use
`SPU_DIRECT`, and loop heads poll pending interrupts. `old_form(text)` strips
exactly those differences (and labels that become unused), so guards keep
auditing the same lifted arithmetic while passes transform the real new text.
Users: `specialize_audio_filter.py`, `specialize_native_geometry.py`,
`specialize_job_merge.py`, `specialize_wws_chain.py`. Rule: re-audit the
lifted code before updating any guard hash; never update a hash just to make a
build pass.

### SPU overlays

MotorStorm runs most SPU work as WWS jobs under SPURS. A workload's policy
module is a raw SPU binary that the real SPURS kernel loads at LS `0xA00`;
`runtime/spu/spurs_policy.c` enters it on a lifted SPU with the
`cellSpursModuleEntry` ABI (`r3` = kernel context at LS `0x100`, `r4` = the
workload's u64 data) and HLEs the kernel side (`select` = keep running,
`exit` = end of run). Job overlays share LS ranges, so a native replacement
must check the resident code owner, not just the base image (overlay 205
runs while policy image 900 stays resident).

## 2. Guest memory

- The guest sees a flat 32-bit space. On POSIX hosts `port/main.cpp` allocates
  `0xE0000000` bytes with `calloc` (lazily backed by the OS) and sets
  `ppu_vm_size` so the loader bounds-checks the rest. Windows reserves the full
  `VM_SIZE` (`0x100010000`) and commits 64 KB pages on fault.
- `sys_ppu_thread_create` places thread stacks at `0xD0000000`; a smaller arena
  breaks every spawned thread. Main stack top is `0x0FF00000`.
- Guest data is big-endian: host hooks use `__builtin_bswap32/64` or
  `vm_read32`/`vm_write32`.

## 3. Timing and vblank model

The PS3 game is driven by RSX vblank interrupts and caps itself by counting
vblanks. With no RSX, `port/main.cpp` synthesizes them.

| Constant / switch | Value | Meaning |
|---|---|---|
| `vblank_period_ns` default | `16683333` (59.94 Hz) | used when nothing else is set |
| `MOTORSTORM_VBLANK_HZ` | 30-1000 accepted on macOS (30-480 elsewhere) | guest vblank rate |
| **macOS** saved cap | 30 FPS = `59.94`, 60 FPS = `119.88` (default), 90/120/144/240 FPS = `180`/`240`/`288`/`480`, Match Display = 2x `NSScreen.maximumFramesPerSecond` (60 fallback), Unlimited = `1000` (500 FPS, the 2 ms `motorstorm_fixed_delta` floor) | `rsx_metal_fps_cap_hz()` |
| `MOTORSTORM_FRAME_VBLANKS` | **macOS** default `2` | vblanks per game frame |
| per-frame interval | `*(TOC+0x7F44)` | read by the vblank handler `0x0087EF88` |

**Key invariant.** Do not raise the frame rate by speeding up a 30 FPS clock.
The original game ran at 30 FPS with 2 vblanks per frame at 59.94 Hz. The port
runs vblanks at 119.88 Hz and keeps 2 vblanks per frame, which releases a frame
every 16.7 ms (60 FPS). `harness_guest_caller()` rewrites the guest's interval
at `*(TOC+0x7F44)` each time the handler `0x0087EF88` is called. Anything timed
in vblanks would now run 2x fast, so game time is corrected explicitly:

- **`motorstorm_fixed_delta(delta, config)`** (hooked into `func_006F5808` by
  `tools/patch_frame_step.py`). Game timers copy a fixed step from their config,
  `1000000 * vblanks / rate * scale` us (33,333 us at 30 FPS). The hook measures
  the real flip-to-flip interval (ignoring gaps of more than 2 flips), clamps
  it to 2-33.3 ms (500-30 FPS, so slow frames slow the game like a PS3
  instead of taking oversized steps), smooths it with a 1/8 running average
  updated once per displayed flip (`MOTORSTORM_DT_SMOOTH=0` disables), and
  rewrites the step as
  `step * real_us * rate / (1000000 * vblanks)`. Slow-motion scale is kept.
  Smoothing matters: frames release on an 8.3 ms vblank grid, so the raw
  interval jumps between 16.7/25/33 ms, and controllers tuned to a fixed step
  (the bike's in-air balance) react to that jitter.
- **Contact support and grid hold** (`port/physics_support.h`; #358, #441,
  #425). The physics solver queues `N = ceil(substep * 479.2)` steps, so a
  resting vehicle is supported with `(N-1)/N` of its weight: 7/8 at 30 FPS but
  3/4 at 60 FPS. `tools/patch_spu_support.py` scales the contact substep in the
  SPU job by `(7/8) * N/(N-1)` when `N` is 2 to 7. The start grid clears each
  vehicle's velocity once per frame from 1.0 s to 2.0 s, so it creeps down
  further at a shorter frame; `tools/patch_grid_hold.py` keeps
  `max(0, 1 - 30 * frame_seconds)` of the vertical speed the chassis really moved
  with (stored velocity plus the solver's `3/8 g * frame_seconds` gravity ramp). Both leave a
  nominal 30 FPS frame (`T >= 1/30 s`) unchanged. The kept share rises
  continuously below `1/30 s`, so a jittered 33.0 ms frame keeps about 1%.
  `MOTORSTORM_RETAIL_PHYSICS_PARITY=1` restores the retail code for
  both at every frame rate. macOS only.
- **`motorstorm_frame_ticks()`** (hooked into `func_00412D6C`, the race lobby).
  The 3-2-1 countdown counts 30 FPS frames. The hook returns 1 once per real
  1/30 s, never more than once per frame, so no count is skipped and below
  30 FPS it counts every frame as the original did.
- **Menus.** Menus advance by fixed increments per frame. **macOS**:
  `motorstorm_frame_step_scale()` scales those increments by the measured
  frame interval against 16,683 us (exact within +-300 us, clamped 0.25-4x),
  so menu pacing is off by default. `func_006E58A4` also runs in races and
  adds a 1/30 s step per 30 FPS race frame, so it takes half that scale. `MOTORSTORM_MENU_REALTIME=0` restores the
  old behaviour; `MOTORSTORM_MENU_PACE=1|0` forces or disables pacing menus to
  60 FPS (`paced_frame_vblanks()`, which keeps the race interval if a lobby
  update happened within the last two flips). Real-time menus at Unlimited are
  still open work (issue 4b.1 in `MACOS-TODO.md`).

If `frame_vblanks` were 0, the rescale would be skipped and game speed would
follow FPS; that is why **macOS** forces 2 even when `MOTORSTORM_VBLANK_HZ` is
set. Correct speed at 30, 60, 120 and Unlimited caps is a release requirement.

## 4. Threads and critical path

| Thread | Where | Role |
|---|---|---|
| Main game (`run_guest`, QoS "main game") | `port/main.cpp` | lifted PPU main thread: game logic, Havok integration, job submission, GCM command writing |
| Render owner (`frame_clock`, QoS "render") | `port/main.cpp` | ticks vblank/flip, drains the GCM FIFO (`cellGcm_rsx_process_fifo`), translates draws, encodes Metal, presents |
| GCM callbacks (`dispatch_gcm_callbacks`) | `port/main.cpp` | runs guest vblank/flip handlers serialized via `ppu_gcm_pump` |
| Optional vblank producer | `MOTORSTORM_VBLANK_THREAD=1` (needs `GCM_VBLANK_COUNTED=1`) | keeps vblank time advancing during a long drain |
| SPURS workers (five) | `libs/spurs/cellSpurs.c`, `runtime/spu/` | lifted SPU policy modules and WWS jobs |
| Havok PPU workers | lifted guest threads | physics; contend on `cellSyncMutexLock` |
| Audio mixer | `libs/audio/cellAudio.c` | final mix and **macOS** limiter |

Frame order on the render owner: tick vblank, tick flip, present a pending
flip **before** draining further (the batch held at a get==put flip boundary is
exactly the completed frame; presenting after the drain shows a mixed frame),
then drain the FIFO, which writes the RSX sync-fence labels the guest waits on.
The FIFO is also drained on the outer loop, not only per tick: the game fences
every render pass on a label, and one 16 ms wait per pass would pace the guest
into single-digit FPS.

Measured critical path on the M1 Max dev Mac (`MACOS-SUMMARY.md`):

- At 1080p/1440p the RSX render thread (FIFO decode, draw translation, Metal
  encode) is at 100% (`sample`: 472/477) and the main PPU thread about 50%.
- 4.12 M0/M0b profiling: pure FIFO parse is only 9.8% active; main PPU
  11.04 ms/frame and Metal GPU 9.89 ms/frame cap the headroom.
- At 720p Unlimited (~15 ms frames, earlier build) the main thread spent about
  23% waiting (Havok `sys_cond_wait` at lr `0x00A8B330`, SPU job-wait spin
  `func_00CF7358` 15%); SPU workers ~20% busy; Havok PPU threads ~12% busy.
- At 4K the GPU is bandwidth-bound (see [`RSX-PIPELINE.md`](RSX-PIPELINE.md)).

Per-core graphs rarely show a single thread at 100% because macOS migrates
threads between cores; use `sample` or `tools/perf/thread_self.py`.

## 5. Platform boundary (macOS vs iOS)

- macOS-only code is guarded with `#if !TARGET_OS_IPHONE` after
  `#include <TargetConditionals.h>` (settings hooks, FOV, Detail Distance,
  menu step scaling, audio limiter, Metal options).
- `port/macos-baseline.json` pins the validated macOS runtime commit used by
  the Xcode macOS target (`tools/build_macos_runtime.py` -> `build/macos-stable/`).
  It is immutable unless a baseline promotion is the explicit task. The active
  development binary is built by `tools/build_macos_1080p60.sh`.
- The iOS app, launch defaults and build tooling were removed from macOS
  `main` (kept in git history); the guards above and [`IOS.md`](IOS.md)
  preserve iOS as a future option.
- Checks: `python3 tools/build_macos_runtime.py --check` and
  `python3 tools/test_macos_isolation.py --compiled`.

## 6. Porting checklist

1. Lift with the same `--code-end`, then apply every hash-guarded hook; treat a
   guard failure as a stop sign.
2. Synthesize vblanks and present only at guest flip boundaries.
3. Keep 2 vblanks per frame and correct time with the three hooks above before
   raising the cap.
4. Drain the FIFO often; the guest blocks on fence labels.
5. Read [`RSX-PIPELINE.md`](RSX-PIPELINE.md) before writing a graphics backend
   and [`CPU-SPU-PERFORMANCE.md`](CPU-SPU-PERFORMANCE.md) before tuning threads.
