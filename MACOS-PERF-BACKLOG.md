# MotorStorm macOS development backlog

Scope is the experimental macOS runner on `codex/macos-window-input`, based on
`macos-translator-opt`. Keep the pinned macOS app and the iOS build separate.

## Features in priority order

1. **Get the CPU path to a stable 60 FPS first (Milestone 1 — Verified on AC Power & Battery Power, including 15-car pack).**
   At Full HD (`PS3RECOMP_METAL_RES_SCALE=1.5`) on the 24-core GPU M1 Max,
   `build/game` (`play-1080p60.command` defaults: Selective ThinLTO + Clang
   PGO + lock-free `spurs_policy` + per-ctx SPU trampoline + ThinLTO-inlined
   `spu_wrch`/`spu_rdch` staging fast paths + `SPU_LOCKLINE_HOST=1`
   `os_unfair_lock` + NEON RTZ WWS culling + `be896a` `58D0` leaf inline +
   native ARM64 particle-vs-OBB fast path + specialized RSX vertex gather +
   `MOTORSTORM_JOB_EVENT_WAIT=0` + `PS3_WORKER_QOS_CRITICAL=havok`) reaches:
   - **AC Power (`pgo7`):** **59.82 FPS** (`race_t=6.91s`, `min=57.14`,
     `disp=59.77`, `16.72 ms` avg, `20.29 ms` p95), **59.33 FPS** in the
     15-car pack with `PS3_ANISO=8` (`race_t=2.59s`, `min=56.98`,
     `disp=59.39`, `worst_max=33.33 ms`), and **57.66 FPS** across the
     immediate green-light 15-car grid launch (`race_t=0.73s`, `min=48.98` vs
     `34.18` baseline, `disp=57.66`, `17.43 ms` avg).
   - **Battery Power (`pgo8`, current `build/game` + `SPU_LOCKLINE_HOST=1`):**
     **59.56 FPS** (`race_t=8.39s`, `min=55.95`, `disp=59.63`, `16.78 ms` avg,
     `21.88 ms` p95) and **58.83 FPS** (`race_t=8.26s`, `min=52.97`), with
     `sample` confirming `spu_wrch` down 38% (`490 -> 304`), `spu_drain_call`
     down 32% (`840 -> 572`), and `cellSyncMutexLock` down to 97 samples.
2. **Fixed Render Resolution setting (Implemented & Verified).** Offers
   `HD (1280×720)`, `Full HD (1920×1080)`, `QHD (2560×1440)`, and
   `4K (3840×2160)` via macOS `View -> Render Resolution`, persisted across
   launches in `NSUserDefaults` suite `com.motorstorm.ps3recomp`
   (`RenderResolutionPreset`, default `fhd`). Explicit
   `PS3RECOMP_METAL_RES_SCALE` env overrides still take precedence;
   unsupported values fall back to Full HD and internal resolution stays fixed
   per launch. Verified with `tools/test_macos_display_layout.sh` and live
   boot round-trip (`default fhd -> saved qhd -> saved 4k -> env override`).
3. **Aspect-correct window and fullscreen scaling (Implemented, Unit-Tested & Metal-GPU-Verified).**
   `eng_blit_to_display` computes a 16:9 aspect-fit `MTLViewport`, clears
   letterbox/pillarbox margins to black when drawable aspect differs from 16:9,
   uses linear filtering when scaling to non-1:1 drawables, enables
   `NSWindowCollectionBehaviorFullScreenPrimary` with black window background,
   and observes resize / backing-scale / screen / fullscreen notifications to
   update `CAMetalLayer.drawableSize` live while keeping internal render
   resolution fixed. Verified with `tools/test_macos_display_layout.sh` and an
   M1 Max Metal GPU render-pass pixel check (`1920×1080` 1:1, `2000×1600` 5:4
   letterbox, `2880×1040` pillarbox, and `3456×2160` 16:10 MacBook fullscreen:
   0 bad bar or image pixels). *(Interactive fullscreen Space transition
   visual check remains for the user.)*
4. **Larger startup window (Implemented & Verified).** Opens at a larger 16:9
   content size (`1809×1018 pt` on the `2056×1285 pt` display, vs `1280×720 pt`
   previously), clamped to `visibleFrame` minus window chrome and centered
   independently of internal render resolution (verified identical across HD,
   Full HD, and 4K launches).
5. **Graphics improvements and Frame Rate settings in `View` menu (Implemented & Verified).**
   Compared separately at Full HD (`1.5x`), QHD (`2.0x`), and standalone `4K (3.0x)` on AC
   Power (see tables below). Every display/graphics toggle is configurable under macOS `View`
   and persisted in `com.motorstorm.ps3recomp`, with `(Restart Required)`
   labeled on controls that cannot change live:
   - `View -> Render Resolution (Restart Required)` (`HD 1280×720`, `Full HD 1920×1080` [default], `QHD 2560×1440`, `4K 3840×2160`)
   - `View -> Shadow Quality (Restart Required)` (`Original 1024×1024`, `High 2048×2048` [default], `Ultra 4096×4096`)
   - `View -> Frame Rate` (`30 FPS`, `60 FPS` [default], `Unlimited` [`240 Hz`]) — applied **live**
   - `View -> Anisotropic Filtering` (`Off`, `4x`, `8x` [default], `16x`) — applied **live**
   - `View -> Anti-Aliasing (FXAA)` (`Off` [default] / `On`) — applied **live**
   - `View -> Sharpening (CAS)` (`Off` [default], `Low (0.15)`, `Medium (0.30)`, `High (0.50)`) — applied **live**
   - `View -> Native 2x MSAA (Restart Required)` (`Off` [default] / `On`; stabilized with lazy MSAA residency & graceful 1× fallback)
   *(HDR Output / EDR and the `View`-menu Controller Vibration / Motion toggles were removed. Instead, in-game Options and Pause Menu changes to Vibration (`0..3`) and Motion Sensor (`0..3`) automatically persist across launches by marking `PlayerOptions` dirty and atomically patching `AUTOSAVE.DAT`'s `ITPO` chunk + CRC32 via `port/player_options_sync.h`.)*
   Closing the macOS window (`s_closed`) forces a final `PlayerOptions` sync and exits cleanly via `port/main.cpp`.
   Explicit environment overrides still take precedence (`PS3_MUTE=1` silences SDL2 device output for unattended runs while keeping `cellAudio` pacing intact). Asset upscaling remains deferred.

## Full HD CPU measurements

25-second captures on The Grizzly using the same runner and scripted throttle.
The race clock was at 18.77, 19.18 and 21.76 seconds at each capture's gate.
Frame dumps were paused during timing. These results measure guest flips.
The baseline and boosted runs did not report compositor presentation during
timing, while event wait alone did. Treat differences as preliminary. The
captures did not cover the busy start or a full race.

| Job wait mode | Guest FPS | p95 frame time | Main CPU per frame | Job polling CPU per frame |
| --- | ---: | ---: | ---: | ---: |
| Spin (current default) | 51.44 | 20.98 ms | 16.46 ms | 4.12 ms |
| Event wait with worker boost | 53.88 | 23.42 ms | 12.99 ms | 1.23 ms |
| Event wait alone | 52.60 | 21.18 ms | 13.20 ms | 1.33 ms |

Both event-wait modes saved roughly 3 ms of main CPU per frame without
meeting the pacing target. Event wait alone registered about 100 pause
attempts per frame across about 71 guest barrier calls. Investigate repeated
notifications before the barrier is satisfied while keeping its bounded
fallback. Keep current defaults until a visible, matched race capture shows
a smoother result.

### Battery, Automatic mode

Keeping the SPU event wait parked until all completion counters were ready
reduced host wait returns from about 97 to 28 per frame. The previous binary
measured 53.88 guest FPS at 23.15 ms p95, and the change measured 51.84 guest
FPS at 24.11 ms p95. Both ran at Full HD with event waits enabled and worker boosting disabled. Their race clocks differed by 2.44 seconds at the capture gate. No
frame-pacing benefit was demonstrated, so the change was removed from the
runner. The repaired lifted job-wait test remains available.

### AC Power, Full HD (`1.5x`) CPU optimization progression (untraced unless noted)

All runs below used `caffeinate -diu`, frame dumping off during the 25 s timing
window, `PS3RECOMP_METAL_RES_SCALE=1.5`, and `PS3_WORKER_QOS_CRITICAL=havok`
unless noted. Runs where the display slept before/during the window reported
`disp=0.00` while still recording real guest flip FPS (`pgo2`/`pgo3`/`pgo4-start-havok`);
`opt2`, `pgo4-mid-havok`, and `traced-pgo4` woke/kept the display active.

| Build / Optimization Stage | Phase (OCR clock) | Guest FPS | Min 1s FPS | Avg / p95 ms | Notes |
| --- | --- | ---: | ---: | --- | --- |
| Baseline + `havok` QoS (`EVENT_WAIT=1`) | Busy start (`1.75 s`) | **45.70** | 34.18 | 22.29 / 31.16 | Pre-runtime-sync fixes |
| + `cellSpurs.c` pthread cond, `spu_drain` / `mfc_for` TLS fixes | Busy start (`4.12 s`) | **49.92** | 37.90 | 20.32 / 26.81 | `untraced-rtfixes-start` (+4.22 FPS) |
| + `spu_thread_rtz` wide skip, `spu_drain_call_fast`, NEON min/max, Hot ThinLTO | Mid-race (`9.67 s`) | **53.52** | 43.00 | 18.87 / 25.36 | `untraced-opt-mid` |
| + Clang PGO (`pgo`), `EVENT_WAIT=0` | Mid-race (`9.74 s`) | **57.35** | 47.09 | 17.52 / 22.46 | `untraced-pgo-mid` |
| + `always_inline` PPU loads/`ps3_gpu_read_sync`, `spu_fi` NEON, `preserve_most` split wide-fix, `cellSpurs` lock-free signaling, `-mno-outline`, fixed ThinLTO flags (no PGO yet) | Mid-race (`9.59 s`) | **58.38** | 48.00 | 17.20 / 20.14 | `untraced-opt2-mid` (15/24 s at 16.67 ms p95) |
| Same + single-lane scalar wide-fix, `e12E10` `--allow-calls` fusion (`A700`+`A87C`), streamlined `ps3_indirect_call` + `pgo4` (`EVENT_WAIT=0`) | Busy start (`1.71 s`) | **57.48** | 46.90 | *(disp=0.00)* | `untraced-pgo4-start-havok` (final 14 s ~59.6 FPS) |
| Winning `build/game` via `play-1080p60.command` (`pgo4`, `EVENT_WAIT=0`) | Mid-race (`58.36 s`) | **59.87** | **58.81** | **16.71 / 19.57** | `untraced-pgo4-mid-havok` (`disp=59.87`) |
| Winning `build/game` (`PS3_FTRACE=1` active, 1.766M spans, `EVENT_WAIT=0`) | Mid-race (`13.96 s`) | **58.98** | — | 16.96 / 19.43 | Main CPU `14.25 ms/f` (`4.23 ms` wait), GPU `12.42 ms/f` (`0.00 ms` wait) |
| + Lock-free `spurs_policy`, per-ctx SPU trampoline, inline `spu_hop_release`, `g_active_ctx` removal, NEON RTZ `wws_native_chain`, specialized `rsx_vertex_packed` (`pgo5`) | Busy start (`1.72 s`) | **57.40** | 48.98 | 17.52 / 21.74 | `untraced-pgo5-start` (`disp=57.36`, `_tlv_get_addr` -78%, rwlock 0) |
| + Native ARM64 RTZ particle-vs-OBB fast path (`port/spu_particle_obb.h` in `A700`, native registers restored) + quiet `CreateTask` log (`pgo7`, current `build/game`) | Grid launch (`0.73 s`) | **57.66** | 48.98 | 17.43 / 21.74 | `untraced-pgo7-grid` (`disp=57.66`, `A700` samples 2295→435) |
| Same (`pgo7`, current `build/game`) | Early pack (`6.91 s`) | **59.82** | **57.14** | **16.72 / 20.29** | `untraced-pgo7-start` (`disp=59.77`, 22/23 s at 59.1–60.9 FPS) |
| Same (`pgo7`) + `PS3_ANISO=8` | 15-car pack (`2.59 s`) | **59.33** | **56.98** | **16.86 / 21.30** | `q-aniso8` (`disp=59.39`, `worst_max=33.33 ms`, GPU 63.4%) |
| + ThinLTO-inlined `spu_wrch`/`spu_rdch` fast paths, `be896a` `58D0` leaf inline, `pgo4.profdata`, `SPU_LOCKLINE_HOST=1` (`pgo8`, current `build/game`, **Battery Power**) | Early pack (`8.39 s`) | **59.56** | **55.95** | **16.78 / 21.88** | `untraced-pgo8-hostlock` (`disp=59.63`; `SPU_LOCKLINE_HOST=1` prevents 18.83 FPS `GETLLAR` spinlock convoy; `spu_wrch` -38%, `spu_drain_call` -32%) |

## Feature 5 graphics measurements (AC Power, `build/game`, 20 s untraced)

| Setting | Internal Res | Phase (`race_t`) | Guest FPS | Min 1s FPS | Display FPS | GPU Busy (mean / max) | Decision |
| --- | --- | --- | ---: | ---: | ---: | --- | --- |
| `PS3_ANISO=8` | Full HD (`1.5x`) | 15-car pack (`2.59 s`) | **59.33** | **56.98** | 59.39 | 63.4% / 70.0% | **Default ON** in `play-1080p60.command` |
| `PS3_AA=fxaa` | Full HD (`1.5x`) | Early pack (`6.73 s`) | **59.80** | **58.00** | 59.85 | 67.2% / 70.0% | Opt-in (compare HUD sharpness visually) |
| `PS3_SHARPEN=0.15` | Full HD (`1.5x`) | Early pack (`4.56 s`) | **58.91** | 52.05 | *(disp=0.00)* | 63.2% / 71.0% | Opt-in (user preference for halos/shimmer) |
| `RSX_METAL_NATIVE_MSAA=1` | Full HD (`1.5x`) | Early pack (`4.29 s`) | **58.82** | 54.06 | *(disp=0.00)* | 72.2% / 83.0% | Opt-in (experimental, +9–13% GPU busy) |
| `PS3RECOMP_METAL_RES_SCALE=3` | **4K (`3.0x`)** *(pre-rotated-3D fix)* | Grid start (`1.77 s`) | **57.06** | 45.15 | *(disp=0.00)* | 64.3% / 72.0% | Superseded below (main 3D was unscaled `1440×1280`) |

### True rotated-scene 3D scaling & dust edge dejitter (`eng_scales` + `PS3_DUST_DEJITTER=1`, AC Power, `PS3_ANISO=8`, `PS3RECOMP_METAL_GPU_TIME=1`)

Scaling MotorStorm's 90°-rotated `1440×1280` / `720×1280` scene targets and `1280×1280` depth target in [rsx_metal_backend.m](vendor/ps3recomp/libs/video/rsx_metal_backend.m) renders the actual 3D world at native Full HD / QHD / 4K, while `PS3_DUST_DEJITTER=1` removes the random per-pixel UV noise offset on the `rsx_tex[4]` dust composite sample to eliminate the speckled halo around vehicles in dust (verified with `MTL_DEBUG_LAYER=1` and visual inspection of `verify-sharp-4k-race`):

| Preset | Scale | Scaled 3D Scene / Final | Phase (`race_t`) | Guest FPS | Min 1s FPS | Max 1s FPS | Race GPU Busy (mean / max) | Notes |
| --- | --- | --- | --- | ---: | ---: | ---: | --- | --- |
| **Full HD** (default) | `1.5×` | `2160×1920` → `1920×1080` | `4.91 s` | **59.54** | **58.25** | 60.84 | 67.3% / 74.0% | `verify-true-fhd` |
| **QHD** | `2.0×` | `2880×2560` → `2560×1440` | `7.66 s` | **59.85** | **58.41** | 60.91 | 77.7% / 89.0% | `verify-true-qhd` |
| **4K** | `3.0×` | `4320×3840` → `3840×2160` | `14.43 s` | **53.59** | 45.00 | 60.84 | 93.2% / 100.0% | `verify-true-4k-2` (GPU-bound) |

### Stabilized Native 2× MSAA (`RSX_METAL_NATIVE_MSAA=1` with lazy MSAA residency, AC Power, `PS3_SHADOW_SCALE=2`, `PS3_ANISO=8`, `PS3_DUST_DEJITTER=1`, `PS3_MUTE=1`)

Removed `(Experimental)` status after hardening `eng_set_sample_layout` / attachment checks with graceful 1× fallback, fixing `sx == 2` scissor rounding, and keeping MSAA surfaces resident across consecutive `RSX_METAL_EARLY_RECORDS=512` batches (`test_metal_msaa_samples` + `test_metal_msaa_engine` + live QHD `MTL_DEBUG_LAYER=1` check `verify-msaa-mtl-2` all passed with zero Metal validation errors):

| Preset | Scale | Scaled 3D Scene / Final | Phase (`race_t`) | Guest FPS | Min 1s FPS | Display FPS | GPU Busy (min / max in window) | Notes |
| --- | --- | --- | --- | ---: | ---: | ---: | --- | --- |
| **Full HD** (default) | `1.5×` | `2160×1920` (2× MSAA) → `1920×1080` | `10.30 s` | **50.77** | 35.99 | 50.62 | 39% / 68% | `verify-msaa-fhd` (`avg 20.12 ms`) |
| **QHD** | `2.0×` | `2880×2560` (2× MSAA) → `2560×1440` | `9.72 s` | **53.61** | 44.08 | 53.54 | 54% / 80% | `verify-msaa-qhd` (`avg 18.81 ms`) |
| **4K** | `3.0×` | `4320×3840` (2× MSAA) → `3840×2160` | `9.01 s` | **31.23** | 24.06 | 31.23 | 50% / 75% | `verify-msaa-4k` (`avg 32.68 ms`) |

### Clear-only depth snapshot fix for 60 FPS boot & Play/Online menus (`rsx_draw_engine.c`)

Explicitly depth-cleared targets (`sink_clear` -> `depth_serial > 0`) previously failed `eng_zdepth_snapshot`'s `had_write` check when no depth-writing draw followed, falling back to synchronous GPU→CPU `eng_zdepth_to_guest` readbacks (`1440×1280` + `1024×1024`, ~83 MB/frame) and splitting menus into 5 command buffers/frame (`cbs=122–140`). Allowing `depth_serial > 0` in `eng_zdepth_snapshot` (verified with `test_depth_clear_only_snapshot` in both normal and `RSX_GPU_PACKED_DEPTH=1` modes) keeps clear-only depth on the GPU:

- **4K boot & Play/Online menu before fix (`diag-menu-4k`):** `24–31 FPS` (`cbs=122–160`), continuous GPU→CPU depth readbacks every frame.
- **4K boot & Play/Online menu after fix (`diag-menu-4k-fixed`, `diag-play-online-menu-4k`):** **locked `59.9–60.0 FPS`** (`cbs=60`, **0** depth readbacks, `depth_stored_to_guest=0`).
- **4K + Native 2× MSAA menu after fix (`diag-menu-4k-msaa`, `diag-menu-4k-msaa-mtl`):** **`58.90–60.09 FPS`** (`cbs=60`), **0** `MTL_DEBUG_LAYER=1` errors.

## Gameplay and controls

- [x] Restore manual language selection in the launcher working copy.
- [x] Shorten DeathCam's automatic timeout from 15 to 5 seconds. The
  built runner respawned the rider about 7 seconds after one overboost crash on
  The Grizzly, including the exit transition.
- [x] Verify physical Space and Up Arrow skip inputs after crashes. (user-confirmed 2026-12-09)
  High-speed wall/boulder collision wreck → slow-mo ragdoll DeathCam → ghost
  respawn back on track → normal driving is now verified end-to-end on
  `build/game` (`verify-wall-crash`: `14-drive-impact-1.png` through
  `17-drive-impact-4.png`, virtual pad input); physical keyboard Space / Up
  Arrow skip still needs interactive confirmation.
- [x] Verify the brief race-start steering delay and reported physical Left-tap
  stickiness on a physical keyboard. Code fixes in place: held all-arrow keys
  (`Left`/`Right`/`Up`/`Down`) now carry into `MAC_KEYBOARD_CONTEXT_GAMEPLAY`
  (`macos_keyboard_map.h`) so holding throttle/steering through countdown responds
  at the green light; `Enter` + arrows now also work in `BOOT`/`UNKNOWN` for
  Language Select; `NSEventTypeKeyUp` and Left-Shift release are always applied
  regardless of window/focus transitions; non-Command game keys are consumed
  instead of forwarded to `[NSApp sendEvent:]`; and `NSEvent` key auto-repeat
  (`isARepeat`) no longer re-latches `s_keyboard_latched` while holding keys such
  as Boost (`Space`).
- [x] Investigate motorbike mid-air shake & uncommanded DeathCam crash report:
  `motorstorm_fixed_delta` handed physics single 25-50 ms steps on hitches;
  it now feeds a running average (5bad4fd, `MOTORSTORM_DT_SMOOTH=0` restores
  the raw step). User confirmed in play that the shake is gone.
- [ ] Wreck fire renders as flickering horizontal streaks (screenshot
  2026-12-09); also broken with `PS3_DUST_DEJITTER=0` and with `RES_SCALE=1`.
- [ ] HUD / menus / timer still soft at 4K (user, 2026-12-09).
- [x] In-race Vibration / Motion Sensor survive a relaunch (user-confirmed 2026-12-09).
- [x] Verify Quit Race after overboost (virtual pad end-to-end on current
  `build/game`): overboost crash → Pause → Quit → confirmed `Yes`/`No` renders
  cleanly mid-crash → selected `Yes` → confirmed full Monument Valley frontend
  menu renders (no black screen) → started Race 2 with active HUD. *(Physical
  keyboard confirmation still recommended on next interactive session.)*
- [x] Verify normal race shadows on the current build: visually confirmed crisp
  bridge overhang and per-vehicle cast shadows across Full HD, `PS3_ANISO=8`,
  `RSX_METAL_NATIVE_MSAA=1`, and 4K screenshots.
- [x] Eliminate blocky/quadratic sun shadow texels on macOS by scaling BOTH
  the `1024x1024` shadow colour target (`eng_color_target_create`) and its
  paired `1280x1024` depth buffer (`eng_depth_target_create`) under
  `#if !TARGET_OS_IPHONE`, keeping world-to-shadow projection aligned. Added
  `View -> Shadow Quality (Restart Required)` (`Original (1024)`, `High (2048)`
  default, `Ultra (4096)`), `PS3_SHADOW_SCALE=1|2|4`, and `GraphicsShadowScale`
  pref persistence:
  - `MTL_DEBUG_LAYER=1` (`verify-shadow-mtl`): zero validation errors;
    `colour 1024x1024 -> 2048x2048` & `depth 1280x1024 -> 2560x2048`.
  - QHD (`2.0x`) 15 s Battery Power benchmarks (`PS3_ANISO=8`, MSAA/FXAA/CAS/HDR off):
    `2x (2048)`: **59.38 FPS** (71–76% GPU busy, smooth edges, zero ghosting);
    `4x (4096)`: **51.00 FPS** (85–93% GPU busy, faint double-edge ghosting on
    thin pole shadows), confirming `2x (2048)` as the default.

## Existing quality settings

Use `tools/play-1080p60.command` in this checkout (respects the persisted
`View` menu settings, defaulting to Full HD `1920×1080`, `2048×2048` shadows,
`8x` anisotropic filtering, FXAA off, CAS sharpening off, and native 2× MSAA off). Leave
screenshot capture off for timed runs. Explicit environment variables
(`PS3RECOMP_METAL_RES_SCALE`, `PS3_SHADOW_SCALE`, `PS3_ANISO`, `PS3_AA`,
`PS3_SHARPEN`, `RSX_METAL_NATIVE_MSAA`, `PS3_MUTE`) override the persisted menu selections.

| Setting | What to compare |
| --- | --- |
| `PS3_SHADOW_SCALE=2` | Shadow map scale (`1`=1024, `2`=2048 default, `4`=4096) |
| `PS3_ANISO=8` | Road and terrain detail at shallow angles |
| `PS3_AA=fxaa` | Smoother edges versus softness in fine detail and HUD |
| `PS3_SHARPEN=0.15` | Mild sharpening, checking for halos and shimmer |
| `RSX_METAL_NATIVE_MSAA=1` | Hardware diagonal 2× MSAA with lazy residency and graceful 1× fallback |
| `PS3_MUTE=1` | Silence SDL2 audio output for unattended runs while keeping `cellAudio` pacing intact |

## Wait chain at 720p Unlimited (TODO 4.1, 2026-12-09)

Trace `~/Developer/motorstorm-work/traces/2026-12-09-720p-unlimited.trace.txt`
(10 s, PGO build of 2026-12-09, 720p, `MOTORSTORM_VBLANK_HZ=240`):

- Main-thread SPU job waits (`func_00CF7358`): 46961 waits in 10 s
  (~64 per frame), mean 30 us, ~1.9 ms per frame.
- During those waits at least one SPU worker runs a job 88% of the time,
  2.31 workers on average. The main thread waits for real job work on 2-3
  workers, not for wake-up latency; the other workers have nothing to run.
- Conclusion for TODO 4.3: help-while-waiting gains little (no extra jobs
  are ready). The lever is the speed of the SPU job code on the critical
  path. All jobs run under the policy image (0x384); split by job module
  with the job-chain sampler (`MOTORSTORM_JOB_CHAIN=1`, port/job_wait.cpp)
  or a `sample` of the SPU workers (earlier: `jobmod_be896a6374ba_e12230`).

## Native copy + NEON vperm + PGO retrain (2026-12-09 evening)

`tools/perf/bench.sh`, interleaved, runs 1 / 2 (run 2 under Spotlight load 50-185):

| Build | cpu (720p) | 4k (GPU 90-98% busy) |
|---|---|---|
| base: always_inline + 4K-race PGO profile | 75.0 / 75.7 | 51.1 / OCR failed |
| + native copy (4.4), old profile | 75.1 / 72.9 | 48.7 / 47.9 |
| + NEON vperm (4.5) + CPU-race PGO profile (0.3) | 79.2 / 77.6 | 46.9 / 53.8 |

CPU-bound +4%, consistent in both runs; native copy alone is within noise.
4K is GPU-bound, so CPU work cannot show there; its spread is noise.

## GPU passes at 4K max (TODO 2.1, 2026-12-09)

Setup: `bench.sh 4k` (720p window, RES_SCALE=3, MSAA 2x, shadows x4, aniso 16,
FXAA, Unlimited), `PS3RECOMP_METAL_LABELS=1`, Metal System Trace attached for
3 s at race_t≈42 s, analysed with `tools/perf/gpu_passes.py`. Traces:
`~/Developer/motorstorm-work/traces/gpu/{race4k,mst-keep}.trace`.

GPU ms/frame before the MSAA fix: Fragment 14.11, Vertex 3.31, Compute 0.85
(GPU busy 93-98%). Top fragment costs:

| ms/frame | enc/frame | what |
|---:|---:|---|
| 4.27 | 3.9 | main scene, 2x MSAA, 2 RTs |
| 2.14 | 5.2 | MSAA to RSX samples (MSAA -> packed transfer) |
| 1.89 | 5.2 | RSX samples to MSAA (packed -> MSAA import) |
| 1.09 | 1.0 | 3840x2160 1x pass (final composite / HUD) |
| 1.01 | 4.0 | depth resolve (game reads depth mid-frame) |
| 0.61 | 4.2 | main scene, 2x MSAA, 1 RT |
| 0.47 | 1.0 | shadow map 4096^2 |
| 0.34 | 1.0 | FXAA |
| 0.30+0.76 vtx | 89.6 | 32x32 passes (90 per frame, separate targets) |

Order within a frame: vertex unpack, 90x 32x32, shadow mip chain
2048..16, shadow 4096^2 (depth cleared), then the 2x MSAA scene split about
9 times by MRT changes, 4 depth resolves, a cube snapshot and MSAA -> packed
transfers when the scene is sampled; then 960x540 / bloom chains (format
115), a 3840x2160 1x pass, FXAA, display blit.

Findings:
- Every pass loads and stores color and depth (only the shadow map and the
  first scene pass clear depth). Each split of the MSAA scene reloads and
  re-stores ~66 MB color + depth: bandwidth, not shading, is the 4K wall.
- Imports were redundant: every present flushes MSAA to packed and marked
  the MSAA copy stale, so the next frame imported the same pixels back.
  Fixed with a "synced" state (`s_eng_msaa_synced`, off with
  `RSX_METAL_MSAA_KEEP=0`): import gone, Fragment 14.11 -> 13.07 ms/frame.
- Remaining transfers (5.7/frame, ~2.6 ms) exist because shaders sample the
  packed 2x1 layout. Removing them means sampling the MSAA texture directly
  (texture2d_ms with manual filtering) -- new TODO 2.9.
- Depth resolves (~1.1 ms) re-run per read; skipping one when the depth was
  not written since the last resolve needs per-draw depth-write tracking.

### 2.2 / 2.4 follow-up (2026-12-09)

Handles in labels (`#rt0,rt1,depth`) showed the 4 main-scene splits with
identical targets came from an early command-buffer cut (every 512 records)
and a cube snapshot. After deferring the cut to resolve boundaries, hoisting
the snapshot and memoryless depth for passes without depth use: main scene
2 passes with 2 RTs per frame, fragment 11.44 ms/frame (from 14.11 at the
start of 2.1). `bench.sh 4k`: all on 60.4 / 59.3; hoist off 57.5 / 60.7;
cut + dummy off 58.6 / 57.4; cpu 77.1 vs 76.7.

### 2.9 / 2.10 (2026-12-10)

Transfers tagged by handle (`MSAA to RSX samples #N` with labels on): #198
for our rg16 resolve, #18 for the game's composite shader, #7 and #8 flushed
at present although nothing read them. Depth resolves: shadow map (1x) plus
three of the MSAA scene depth, with a depth write before each (sequence per
frame on depth #8: clear, Z, Z, S, Z, S), so resolve reuse never applies.
After present-targeted sync and in-place MSAA reads: 1 transfer per frame,
fragment 10.66 ms/frame. `bench.sh 4k`: all 63.7 / 64.0, MSAA_DIRECT=0
62.6 / 62.5; cpu 77.7.

## MetalFX Temporal inputs (TODO 3.4 research, 2026-12-10)

Vertex constants of one race frame (temporary dump, 6000 draws) and the
translated shaders (`RSX_ENGINE_SHADER_DUMP`):

- Scene vertex shaders (main pipeline): `world = M_obj(c256..c259) x local`,
  `clip = M(c64..c67) x (world - c68)`; `c69..c72 x world` goes to a texture
  coordinate (shadow map projection). Per frame ~820 scene draws share one
  c64..c68 block (camera view-projection + camera position); ~830 use other
  shaders that ignore those registers. The camera moves smoothly frame to
  frame (c68 127.33 -55.35 326.48 -> 127.37 -55.37 326.44 -> ...).
- `vp_posoffset` (c513) is added as `pos.w * posoffset` after the program:
  a sub-pixel jitter can be written there for camera draws at encode time.
- The 3D scene targets are portrait (720x1280 guest, 2160x3840 at 4K) and
  the composite samples them with swapped coordinates (`tc0.zx`): the game
  renders the scene transposed. Depth and motion for MetalFX (landscape,
  display space) need that transpose.
- Per-object motion: each object has its own c256..c259 per draw; draws are
  not tied across frames (stage offsets change), so previous object matrices
  are not available without matching draws by guest vertex address +
  pipeline + order. Camera-only motion vectors make every moving object
  (cars, mud, particles, the player's car at the screen centre) ghost.

Options: (a) camera-only motion + MetalFX Temporal with a reactive mask
(still ghosts on cars); (b) per-draw previous-matrix matching (guest VB
address + pipeline + draw index) and a motion output added to the scene
shaders (MRT or a second pass) - correct but large; (c) stay with Spatial and
spend the effort on 2.7 / B5 image quality.

## macOS 27.2.1 / Xcode 27.2 upgrade benchmark (2026-12-14)

- **Environment:** `macOS 27.2.1` (`26B131`, `Darwin 27.2.0`, M1 Max `T6000`), `Xcode 27.2` (`27B52`), `Apple clang version 21.0.0 (clang-2100.4.1.1)` (`arm64-apple-darwin27.2.0`), AC Power. Offline `xcrun -sdk macosx metal` reports missing `MetalToolchain` (runtime MSL compilation unaffected).
- **Build:** `BUILD_DIR=build/macos27-pgo PGO_PROFILE=~/Developer/motorstorm-work/profiles/2026-12-09-cpu720-race.profdata sh tools/build_macos_1080p60.sh`, ad-hoc signed, installed as `build/game/MotorStormRecomp` (SHA-256 `0d19e9d05eed668e0bd7c66fd99e0bea839508d0d20532ce1c24b50afd24f2b1`). Pre-macOS 27 binary backed up at `~/Developer/motorstorm-work/backups/pre-macos27-4a4978a3-MotorStormRecomp` (`77cbdc0c47c0c0778892ab2cf39287fbd888a4462c5a15958b037382c800a3d6`).
- **Compiler notes:** `rsx_metal_backend.m` compiled cleanly (`sd.lodBias` now enabled by SDK version check); new warning at `rsx_metal_backend.m:6535`: `reactiveTextureUsage` deprecated in macOS 27.0 (`reactiveMaskTextureUsage`).
- **Metal capabilities (`[RSX metal] capabilities (macOS 27.2)`):** `MetalFX spatial=1 temporal=1, frame interpolation=1, 10-bit output=1, LOD bias=1` (`frame interpolation` and `LOD bias` newly active vs macOS 15).
- **Unit tests:** `tools/test_runtime.sh` (`test_rsx_draw_engine`, `test_fp_cached_size`, `test_surface_seed`), `tools/test_macos_display_layout.sh`, and `tools/test_metal_depth_ms_resolve.sh` all passed.
- **Load caveat:** Post-upgrade `mediaanalysisd` (~294-340% CPU) and Spotlight daemons were active; `uptime` 1-min load before batches: A `12.32`, B `58.40` (immediately after Batch A), C `48.77` (immediately after Batch B). All runs interleaved (`tools/perf/bench.sh`, 1280x720 minimized window, `PS3_MUTE=1`, `PS3_VSYNC=0`, `MOTORSTORM_VBLANK_HZ=240`, `--start-after 140`, 18 samples).

| Run | Binary | Mode | Race clock | Mean FPS | Min / Max 1s | GPU busy (last 18) | Notes |
|---|---|---|---:|---:|---:|---:|---|
| macOS 15 `b-ab-game` / `b-ab2-game` | pre-upgrade (`4a4978a3`) | `cpu` (720p) | 60.97 / 61.53 s | **87.11 / 87.27** | 75.92 / 95.12 | — | macOS 15 baseline (2026-12-13) |
| `b-macos27-cpu-1` | Xcode 27.2 rebuild | `cpu` (720p) | 45.73 s | **92.45** | 81.04 / 96.89 | 65–73% | Batch A |
| `b-macos27-oldbin-cpu` | pre-macOS 27 backup | `cpu` (720p) | 52.06 s | **90.33** | 80.02 / 96.02 | 65–69% | Batch A |
| `b-macos27-cpu-2` | Xcode 27.2 rebuild | `cpu` (720p) | 61.25 s | **80.60** | 46.05 / 94.73 | 63–72% (`38%` 1 s) | Batch B; 1 s stall at `46.05` (load/wreck) |
| macOS 15 summary | 2.9/2.10 baseline | `4k` max | ~40 s | **63.9** (`63.7 / 64.0`) | — | 94–99% | macOS 15 `bench.sh 4k` |
| `b-macos27-4k-1` | Xcode 27.2 rebuild | `4k` max | 59.31 s | **66.50** | 62.09 / 70.96 | 91–100% | Batch B |
| `b-macos27-oldbin-4k` | pre-macOS 27 backup | `4k` max | 59.90 s | **66.56** | 62.99 / 71.16 | 92–99% | Batch C |
| `b-macos27-4k-2` | Xcode 27.2 rebuild | `4k` max | 59.69 s | **65.67** | 61.05 / 68.92 | 92–99% | Batch C |

- **Takeaway:** On macOS 27.2.1, 4K max gained ~+2.2 FPS (`66.1` / `66.56` vs `63.9` on macOS 15, +3.4%), matching within noise between the pre-upgrade binary (`66.56`) and Xcode 27.2 rebuild (`66.09` mean). 720p CPU hit `92.45 / 90.33` early-mid race (`45.7–52.1 s`) and `80.60` at `61.25 s` (with a single `46.05` hitch under `mediaanalysisd`/post-batch load); retest when idle if needed for an exact CPU delta.
