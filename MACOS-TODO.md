# MotorStorm macOS: open work (index)

Details, history and results live in GitHub issues
(https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues); this file
indexes open issues and includes a short play-test checklist. Every item is mandatory (user
decision, 2026-12-09). Rules: `AGENTS.md`. Build/benchmark: `MACOS-SUMMARY.md`.
Engine docs: `docs/` (index in `README.md`); iOS is a preserved future option
(`docs/IOS.md`), not tracked here.

Standard verification unless an issue says otherwise: `tools/perf/bench.sh
<name> 4k` and `cpu`, two runs each, idle machine; correctness = race to the
HUD, menus, an overboost wreck, Quit Race, a second race; pixel-diff frame
dumps where rendering changes.

## Execution Plan (in order)

1. **Step 0 — DONE.** [0.7](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/97) completed. Stage 1 is next.
2. **Stage 1 — Stutters & User-Reported Bugs:** Fixes and diagnostics landed for [`B22`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/96), [`B21`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/99), [`B24`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/108), [`B25`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/109), [`B26`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/110), [`B27`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/118), [`B15`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/80), [`B16`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/81) Part 2, [`B11`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/74), [`B5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/21), and `1.10` (#111, closed) (installed in 2026-12-23 Wave C PGO `4121f7e`) and moved to Manual tests pending (user). B20 (#98), B28 (#123), #119, #126, #134, #147, and #152 are closed; [`B1`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/17) is paused awaiting RPCS3 upright bike wreck reference ([`#145`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/145)). [`B23`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/103) is in progress. `1.9` (#105), #129, #138, #144, #149, #199 and #210 are closed. Active next: [`#426`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/426) (vehicle/wheel sinking + Gagliano chassis clipping), [`4b.1`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/61), [`B24`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/108) remaining, [`#193`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/193) (bench heading), [`Docs`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/114), [`#121`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/121), [`#130`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/130), [`#131`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/131), [`#137`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/137), [`#140`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/140), [`#142`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/142), [`#143`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/143), [`#145`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/145).
3. **Stage 2 — Visual Polish:** [`2.12`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/71) (boost gauge & soft HUD elements at 4K + shadow edge PCF; #181 fixed the lost gauge pixels), [`2.8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/44) (prop draw distance + optional tiers >2x), [`2.14`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/113) (track visual quality), [`2.15`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/469) (DONE in Stage 3c. Hybrid mip bias, QHD HUD sharpening, and BC7 texture packs shipped in PRs `#526`, `#527`, and `#530`).
4. **Stage 3 — Performance (CPU & QHD -> 120 FPS [`<= 8.33 ms/f`], 4K GPU -> locked 60+):** Wave C PGO (`#141` closed, `#36` Outcome B, `#180`, `#197`, `#198` landed), `#373` (PPU indirect/TLS), `#219` (snapshot pool, 4K `57.78 -> 75.67 FPS`), `#209` (depth twins), `#422` (B8 dirty rects), [`#487`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/pull/487) (`#110` B8 `seed_serial` alias fix, `744bcec`), clean Stage 3 CPU stack PR [`#492`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/pull/492) (`497b0f8`, `ppu-ctx-trampoline-60`, `spu-bi-fusion-51`, `e1540-4be0-neon-51`), PR [`#496`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/pull/496) (`#369` FIFO pack default ON, `+2.21 FPS` cpu), and PR [`#502`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/pull/502) (`#52` Havok ulock/GETLLAR redesign, `+2.06 FPS` cpu / `+4.98 FPS` `min_1s`, `10202a3`). Installed Stage 4 (PR [`#556`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/pull/556), `main` @ `3ae3f2a`) won `6/6` pairs over Stage 3d in the same-session `720p cpu` ABBA (`109.60 -> 111.86 FPS`; do not compare across sessions). Next (Stage 4b, `profile-stage4-next-06ms`) for the remaining `~0.61–0.62 ms/f` (`8.94–8.95 -> 8.333 ms/f`, `120 FPS`), ranked by ROI; ceilings in brackets: (1) SPURS/WWS dispatch glue (`~0.48 ms/f`), (2) cap `e12E10` lanes in `e1CD90` batch 1 (`0.19–0.25`), (3) finish the four `#58` leaves (`0.327`) and audit the Havok `cellSyncMutexLock` holder (`0.14–0.20`); `00A2ECAC` (`0.115`) is in reserve and not on `#58`. Stage 1 tracks remaining bug follow-ups. GPU and runtime queue: fresh `.gputrace` capture, [`#215`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/215) (native 4K particle cost), [`#96`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/96) (Steps 0 and 1 and shared cache via PR `#516` DONE. Step 2 remains open), compact `MTLVertexFormat` (`Half4`/`Short4Norm`/`UChar4Norm`), frame `@autoreleasepool` / [`4.11`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/77), `-Wl,-dead_strip`, [`B8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/68), [`2.13`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/84), [`4.9`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/51) / [`4.10`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/52). Dropped after A/B or audit: [`#192`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/192), [`#174`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/174), Rank 1 of [`4.11`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/77), `e1CD90` `job_merge --allow-calls` (`90df04ac`, `-3.53 FPS` cpu), global [`2.5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/41) FP16 (`1.9 px` UV error at `3840`), and [`2.3`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/39) colour dummy (`0` gain).
5. **Stage 4 — Automation & Phase 5:** [`0.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/88) (AI driver gameplay tests), [`3.4`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/48) / [`3.5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/49), [`5.1`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/62)–[`5.4`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/87) (HDR, Frame Gen, Driveclub study), [`3.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/112), [`5.5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/115), [`5.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/116), [`5.7`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/117), [`5.8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/132).

*(Remaining user play-tests: `M2, M6, M9, M10, M11, M13, M17, M18, M19` + Stage 1 fixes checklist.)*

## Stage 4 follow-ups

- [`#555`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/555) TSan races in `spu_stop` / `sys_spu_thread_group_join_handler` plus a thread leak (`TEST_SANITIZE=thread sh tools/test_spu.sh`, pre-existing).
- [`#559`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/559) Redundant `si->lock` re-acquisition in targeted `spurs_signal_lanes`.
- [`#560`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/560) Main-thread `cellSpursReadyCountStore` sleeps on `si->lock` held across admission.
- [`#553`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/553) WWS classify replay context guard capture rejections.
- [`#554`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/554) Lifted PPU registry registration lifecycle.
- [`#548`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/548)–[`#552`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/552) Native PPU math review findings on the parked, unmerged `#58` branch (`f6147ed`), not shipped Stage 4 code.

## Stage 3d follow-ups

- [`#537`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/537), [`#539`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/539), [`#540`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/540) Open follow-ups referenced by the `SPU_GETLLAR_WAIT` PR (`#546`).
- [`#542`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/542) PGO build wrapper suppresses profile warnings after `EXTRA_FLAGS`.
- [`#543`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/543) CPU PGO training logged three startup present timeouts before recovering.
- [`#544`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/544) Stale-profile warnings cover five weak fallback definitions.

## Stage 3c follow-ups

- [`#517`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/517) Separate the slow and fast 4K routes for benchmark comparisons.
- [`#518`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/518) Record `PPU_CSCHECK` in 4K benchmark configurations.
- [`#520`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/520) Investigate M1 cold-cache fragment compilation with mip bias.
- [`#525`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/525) Wire the guest sampler test into `tools/test_metal_bias.sh`.
- [`#528`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/528) Exclude shader-decoded tangent normal maps from HD texture candidates.
- [`#529`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/529) Audit slow 4K runs with a 1024 MiB texture budget versus the 256 MiB default.
- [`#531`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/531) Check first-HUD OCR that accepts a `WRONG WAY` match in multi-race smoke.

## Native Decompilation & Bottleneck Plan (Step-by-Step toward QHD 120 / 4K 60+)

Target budget: `<= 8.33 ms/f` (`120 FPS` at QHD) and locked `60+ FPS` at `4K`.
Installed Stage 4 (PR `#556`, `main` @ `3ae3f2a`, Clang PGO) averaged `111.86 FPS` (`8.95 ms/f`) in its same-session `720p cpu` ABBA vs Stage 3d (`109.60 FPS`); `~0.62 ms/f` remains to `<= 8.333 ms/f`.
Already translated to native C / NEON: `port/native_geometry.h` & `port/wws_native_chain.h` (`ms_wws_classify_batch`, `ms_spu_wide_fix_*`, `ms_e12e10_a87c_fast_skip`), `port/ppu_native_copy.h` (`func_00D18624` memcpy), `port/ppu_counting_wait.h`, `port/ppu_vmx_neon.h`, `port/spu_semaphore_wait.h`.

Translate lifted guest code and bottlenecks to native in this exact dependency order:

1. **Step 1 — Attribute waits & critical path first (`#187` -> M1 trace) [When: NOW, before any new native rewrite]**
   - **What:** Merge `#187` opt-in `MOTORSTORM_PASSIVE_METRICS` (`PW_JOB_PAUSE`, `PW_SYNC_MUTEX` + `PS3_WAIT_LOG=1`) and run `MOTORSTORM_JOB_CHAIN=1` + `sample` on Stage 3c (`682d60f`).
   - **Why:** Earlier profiles (`opt-spu-source-audit`) show the main PPU thread spends ~`37.5–40%` waiting (`~2.30 ms/f` WWS spin `func_00CF7358`, `~2.39 ms/f` Havok `sys_cond_wait` at `lr 0x00A8B330`) vs `~7.52 ms/f` compute. Rewriting off-critical-path PPU math gives zero FPS gain.
   - **Done when:** Updated ms/frame split across WWS jobs, Havok waits, and main PPU compute is measured on Stage 3c.

2. **Step 2 — Cut cross-thread waits & synchronization stalls (`#52`, `#51` wait policy, `#54`) [When: Immediately after Step 1 proves where wait ms/f sits]**
   - **What:** Eliminate avoidable lock/cond round-trips across Havok (`vendor/ps3recomp/libs/sync/cellSync.c`, `func_00B9FCD0` -> `func_00A8B898`) and WWS critical-path barriers (`port/job_wait.cpp`, `#158` launcher convergence, `#54` QoS placement, `#55` help-while-waiting only if runnable backlog coexists with parked workers).
   - **Native translation rule:** Replace guest spin/sync loops with host-native wait primitives (`cellSync` / barrier fast paths) only where `PW_*` + ftrace prove critical-path savings.
   - **Done when:** Interleaved `cpu` A/B beats current baseline reliably (`native.log` clean, physics parity preserved).

3. **Step 3 — Critical-path CPU work**
   - **Done in Stage 3d:** `#51` `e1CD90` Option A2 (PR `#545`) and `#52` `SPU_GETLLAR_WAIT` (PR `#546`). Together they gained `5.79 FPS` and cut `0.49 ms/f` in `720p cpu` (`3/3` pair wins).
   - **Done in Stage 4 (PR `#556`):** WWS classify NEON, SPU NEON/memset leaves, per-image overlay dispatch cache and `e1CD90`/`e12230` tail-call BI fusion. `e12230` is `-25.8%` per job (`127.6 -> 94.7 us/job`), tail wait drained, `+2.27 FPS` (`6/6` pair wins). Remaining main-thread time: PPU non-wait CPU `~6.0 ms/f`, Havok join wait `~1.55`, `e1CD90` tail `~0.9`, `e1540` tail `~0.5`.
   - **Done in Stage 4b so far:** lockless SPURS hand-off (PR `#581`, `+3.40 FPS`, `3/3` pair wins) and the `e1540` denormal fix (PR `#610`, `-3.7 us/job` in replay, no proven FPS gain).
   - **Next (Stage 4b, ranked; benchmark each alone, savings do not add):** the remaining gap is `~0.61–0.62 ms/f` (`8.94–8.95 -> 8.333 ms/f`). (1) SPURS/WWS dispatch glue: queue-line and instance locks, repeated policy DMA copy, microstepped branches (ceiling `~0.48 ms/f`). (2) Cap `e12E10` lanes in `e1CD90` batch 1, behind an env switch; watch RSX semaphore wait (`0.19–0.25`). (3) Finish the four [`#58`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/58) leaves (`008E1C2C`, `008E2A54`, `00B7D2D8`, `00078E88`; ceiling `0.327`) and audit who holds the Havok `cellSyncMutexLock` (`0.14–0.20`). Reserve: `00A2ECAC` (`0.115`; not on the `#58` branch), `00D4CCC4`, `00A3AD78`.

4. **Step 4 — DONE in Stage 3c.** The per-context PPU trampoline shipped in PR `#492`. PR `#519` enabled whole-program PPU non-volatile reload elimination by default (`#60`). Full 4K verification with `PPU_CSCHECK=1` was clean, and 720p CPU gained `2.62 FPS` in the PR benchmarks.

5. **Step 5 — Additional PPU vector routines after the `#58` work in Step 3**
   - **What to translate (verified candidates):**
     - `func_00079CBC` (`unit 002`, `1.32–1.7%` main PPU, VMX + FP math, 620 lines).
     - `func_00D4CCC4` (`1.45%`) / `func_00A3AD78` (`1.10%`) if >= `1.5%` in updated profile.
     - `func_00AF1368` (`unit 079`, `1.23 ms/f` Havok helper self-time) ONLY if Havok compute (not wait handoff) caps main-thread frame time.
   - **Method (`patch_native_copy.py` template):** Hash-guarded lifted-body swap to native C + NEON (`vm_raw_*` dirty-page / push-lock respected for any GPU-owned destination), byte-identical differential checks including NaN/denormal/`VSCR[NJ]`.

6. **Step 6 — Native Metal / 4K GPU Budget (`#215` -> `#39` -> `#41` -> `#84`) [When: Independent GPU track anytime for `4K 60+` / `QHD 120` GPU headroom]**
   - **Why separate:** At `4K`, GPU is `95.6–97.5%` busy (`76.5` FPS); CPU rewrites add ~`0` FPS at 4K until GPU passes shrink.
   - **Order:**
     1. `#215` / `#68`: cut native `4K` particle raster/bilateral cost (`~6.9 FPS / -10.5%`).
     2. `#39`: memoryless MSAA (`MTLStorageModeMemoryless`) on TBDR render targets that only need resolved output.
     3. `#41`: translate RSX half-precision fragment ops to native Metal `half` / `FP16` ALU (global pass dropped; selective only if trace proves ALU limit).
     4. `#84`: remaining full-resolution 4K passes & bandwidth (`B8` dusty drop).
7. **Step 7 — Apple Silicon Architecture Tracks (2026-12-27 Brainstorm; keep parity default, heavy shortcuts behind Settings toggles)**
   - **Telemetry baseline:** Capture a fresh Xcode Metal System Trace (`.gputrace`) on `main` post-`#423` (`4K` & `QHD`) to measure remaining Fragment / Vertex / Encode shares.
   - **Shader and PSO cache (`#96` / `B22`):** Steps 0 and 1 and the shared `PS3RECOMP_MSL_CACHE` from PR `#516` are done. Step 2 remains open for `MTLBinaryArchive` and first-seen fragment compilation. Issue `#503` is closed. The traced zero-compile spikes occurred on Race Restart frames during the main PPU Havok reset.
   - **Native compact `MTLVertexFormat`:** Keep `Half4` / `Short4Norm` / `UChar4Norm` in Metal instead of widening all RSX vertex attributes to `16 B` `MTLVertexFormatFloat4` (`rsx_metal_backend.m:5565`, `rsx_vertex_fetch.c`; keep `CMP` `11-11-10` unpacked safely) — cuts both `7.9 ms/f` RSX CPU unpack and `2.5 ms/f` GPU vertex bandwidth.
   - **Host encode pooling & pass cuts (`4.11` / `#77`):** Wrap the per-frame Metal encode loop in `@autoreleasepool`, avoid `s_eng_stages` ring `fence` waits, eliminate remaining `newBufferWithLength` allocations and redundant `endEncoding` pass splits.
   - **Whole-target `-Wl,-dead_strip` & fresh PGO retrain:** Retrain `main-cpu4k.profdata` post-`#423` (unlocking `#191` constant-target SPU branches) + apply `-dead_strip` to strip unused HLE/FFmpeg code from the `181.7 MB` binary.
   - **Efficiency / base Apple Silicon later:** SPU Multistream audio DSP (`2.91 ms/f` off critical path) only revisited when tuning base M1 / M5 / iOS P-core & thermal pressure.
   - **Explicitly skipped (retail parity & SPU/TBDR reality):** Host RSX frustum culling (already done on SPU in `port/wws_native_chain.c`), `MTLVisibilityResultMode` / Z-cull emulation (SPU occluders + Apple TBDR HSR/early-Z handle it; queries risk stalls), and billboard impostors.

## Manual tests pending (user)

Launch: `cd ~/Developer/motorstorm-worktrees/macos && ./tools/play-1080p60.command`.
The user reports results; a pass closes the issue (and its fixed item), a
failure reopens or creates a bug.

- [M2](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/2) Manual test - Menu and vehicle select speed at Unlimited
- [M6](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/5) Manual test - GPU bandwidth, bottlenecks and overdraw in Xcode
- [M9](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/8) Manual test - 10-bit gradients, colors and texture bias availability
- [M10](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/9) Manual test - MetalFX Spatial image quality, HUD and FPS
- [M11](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/10) Manual test - Motion blur grain on dirt at 1440p and 4K
- [M13](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/12) Manual test - Tearing and refresh rate with VSync at Unlimited
- [M17](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/65) Manual test - Dust and smoke edges around cars at 1080p and 4K
- [M18](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/66) Manual test - Menu and vehicle-select animation speed at Unlimited
- [M19](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/67) Manual test - MetalFX Temporal image quality while racing

### Stage 1 + Wave C play-test checklist (2026-12-23 PGO build `4121f7e`)

Later merges (up to `c0f5c08`) are not installed; Match Display, live frame-rate
switching (#105) and the gauge fix (#181) can be play-tested only after the next install.

- [`B23`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/103) *(in progress)*: L2 Grizzly saturation and sRGB colors (and dimmed track/MotorStorm logos after Quit Race).
- [`B28`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/123) *(closed — verify in play)*: Motion Blur at `150%` while paused and driving (check mud/sign stripes gone).
- [`B25`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/109): L3 FPS and canyon mud ruts (and overcast darkness vs RPCS3).
- [`B24`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/108): slow-frame clamp, steering feel, `F3` scaling (and 30 Hz vs 60 Hz RPCS3 parity).
- [`B22`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/96): steady 4K racing stutters after first track warmup (also check `#197` SPURS inline admission for any hitches).
- [`#126`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/126) *(closed — verify in play)*: AERIAL menu movie playback (no runaway log).
- [`B15`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/80): tyre ruts deepening as cars drive (`RSX_B8_SURFACE_FEEDBACK=1` already default).
- [`B21`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/99): if ego wheel ghost still appears, note whether seen while driving or only when paused (pass-dump trigger ready).
- [`B27`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/118): ego dust lighting vs terrain (RPCS3 reference check).
- [`B16`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/81) / [`B5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/21) / [`B11`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/74) / [`#215`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/215): check 4K point sprites, bike rider legs & ego vehicle silhouettes in dust/mud/smoke — compare default native 4K particles (`58.75` FPS) vs `RSX_METAL_PARTICLE_MAX_SCALE=1.5` bilateral mode (`65.64` FPS).
- [`1.10`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/111) *(closed — verify in play)*: verify default macOS username and custom player name override.

## Bugs

- [B1](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/17) Fix the vehicle sinking into the ground in wreck scenes (GPU, MSAA, FOV, Detail Distance, DeathCam 5s, rut feedback, `SPU_SEMAPHORE_WAIT`/`SPU_ASYNC_REUSE`, and all 10 lifted WWS overlays ruled out; wheels are collision-less ray-cast locators; paused awaiting RPCS3 upright bike wreck reference in [#145](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/145))
- [B4](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/20) Reduce coarse motion blur grain at high resolutions
- [B5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/21) Fix blocky dust and particle edges against cars and terrain (pack shift, 2-sample MSAA seed, and 4K native chain/bilateral composite landed; awaiting M17/4K leg play-test)
- [B8](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/68) Find the 45-55 FPS drop at 4K in crowded, dusty races
- [B11](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/74) Fix mud and smoke particles (4K native particle chain default, pack shift fix, and 4K bilateral fallback landed; awaiting 4K play-test)
- [B14](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/79) Surface/zeta eviction follow-ups (display buffers pinned; Vulkan snapshot handle open)
- [B15](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/80) Tyre rut surface feedback enabled by default in `play-1080p60.command` at ~0.5 FPS cost (#128), awaiting user play-test
- [B16](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/81) Upstream draw-engine ports complete. Part 2 pending for `cellSync`, point size, and `29154bc6`
- [B19](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/85) FPS drops to ~24 when stuck
- [B21](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/99) Ego wheel and undercarriage shadow artifacts (pass-dump alpha/MRT logging landed in #124, awaiting user play-test)
- [B22](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/96) Racing stutters and lower FPS (Steps 0 and 1 and the shared cache are done. Step 2 tracks `MTLBinaryArchive` and first-seen fragment compilation)
- [B23](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/103) L2 Grizzly gamma and dimmed logos after Quit Race (sRGB layer fix landed in #122; in progress)
- [`B24`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/108) FPS-dependent physics, jumping and boost plus dropped left steering (#147 EMA, 30 Hz F3 hook, <30 FPS bound, flyby state-0 scaling, cap-switch/gap EMA reset, and `cellPad.c` single-lock fix landed in #150/#151/#153; boost/steering/jump & RPCS3 parity open)
- [`B25`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/109) L3 darkness and low FPS (1024–4096 B8 async rut maps landed: L3 4K rose from 38.4–39.4 to 56.0–58.8 FPS; RPCS3 overcast check open)
- [`B27`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/118) Ego dust stays uniformly light across terrain and lighting (shader uses vertexColour + auto-exposure; RPCS3 check open)
- [`#426`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/426) Vehicles sunk on selection screen, bike rear wheel sunk in finish video, and Italia Gagliano chassis clips wheels in animations
- [`#121`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/121) RSX surface eviction drops GPU contents without guarded write-back
- [`#130`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/130) Menu movies play ~10% slow (27 pictures/s vs 29.97; guest menu runs at 54–55 FPS)
- [`#131`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/131) macOS boundary checks cannot run because `build/macos-stable/source` is missing
- [`#142`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/142) `wreck_capture` menu cursor / OCR check misses target state
- [`#143`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/143) Detached tyre falls through ground in wreck scenes
- [`#145`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/145) RPCS3 upright bike wreck reference check on Ticket #01 (follow-up for `#17`)
- [`#193`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/193) Bench harness: ~40% of `bench.sh cpu` runs rejected for `WRONG WAY` at normal race clock (56.6 s); likely cause (closed `#217`), bike parked at an uncontrolled heading
- [`#215`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/215) Native 4K particles (`#139`) cost ~6.9 FPS (−10.5%) and deeper lows at 4K (2026-12-23, installed build; particle-zeta view part landed in #243, rest open)
- [`#218`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/218) Fallback depth `s_depth` lacks `ShaderRead`/`PixelFormatView` for MSAA import (latent)
- [4.12](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/86) Split the RSX render thread into FIFO decode and draw translation/encode threads (paused after M0/M0b/design/M5a + #89–#92 fixes: FIFO parse only 9.8% active, Main PPU 11.04 ms/f + GPU 9.89 ms/f cap headroom; Boundary B & Mode 2 on hold)

## Other open follow-ups

- Bench and diagnostics: [#173](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/173) separate builds differ by ±2–3 FPS; [#178](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/178) rare `test_gcm_spu_put_kick` assert; [#240](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/240) ftrace overstates SPU dispatch gains; [#260](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/260) 4K `WRONG WAY` with an on-time start; [#271](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/271) first run in a fresh worktree rejected (cold shader cache).
- CPU and SPU: [#137](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/137) lifted C++ bodies predate the PUSH-page lock; [#158](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/158) launchers disagree on SPURS/job env defaults; [#206](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/206) vector and byte-reversed stores bypass lock-line coherence; [#207](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/207) DMA PUT to a watched line not committed; [#231](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/231) SPU pipeline ignores two options; [#239](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/239) job arithmetic drops the A87C fast skip; [#270](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/270) `MOTORSTORM_INLINE_STORES` is inert.
- RSX and Metal: [#140](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/140) particle rewrite hardening; [#156](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/156) pipeline table overflow drops draws; [#233](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/233) uncached program scan assumes contiguous pages; [#234](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/234) macOS 27.3 deprecation warnings; [#258](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/258) ramp skip also hits a menu cutout draw; [#264](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/264) menus would run too fast above ~240 FPS (from code reading, not reproduced); [#629](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/629) uncached shaders are translated on the draw thread; [#630](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/630) failed Metal init paths return without teardown; [#631](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/631) an explicit all-zero vertex attribute is read as `(0,0,0,1)`; [#636](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/636) WPOS window height and offset are always 0; [#638](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/638) raw FOGC in D3D12 literal shaders; [#644](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/644) 2D copies and B8 publishing can pass the end of video memory.
- RSX program lookup and IO remaps: [#235](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/235) skipped tail check; [#236](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/236) unneeded tile fence; [#237](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/237) mixed atomic/volatile mask; [#238](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/238) address wrap; [#251](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/251) stale tile state; [#252](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/252) starvation and scratch growth; [#253](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/253) remapped length on the old pointer; [#254](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/254) custom resolver tail remaps; [#255](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/255) IO table race; [#257](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/257) fallback deadlock; [#262](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/262) mixed mappings on the last attempt.
- Tests that do not build, run or pass: [#200](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/200) shadow compare; [#201](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/201) depth bounds/clamp; [#202](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/202) depth MS resolve; [#203](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/203) vertex snapshot; [#204](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/204) poly offset; [#205](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/205) B8 feedback; [#220](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/220) eight SPU drivers; [#230](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/230) SPU pipeline fixture; [#266](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/266) MSAA engine; [#269](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/269) draw-engine host present; [#635](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/635) `test_fp_decompiler`; [#645](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/645) `test_vertex_packed`.
- Test gaps: [#241](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/241) packed stencil in the depth-only export; [#256](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/256) invalid thread join in the remap test; [#263](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/263) custom-reader test misses live tile lookups.
- Ideas from other projects: [#641](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/641) online play on community servers; [#642](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/642) selected fixes from upstream ps3recomp

## Runtime review follow-ups

- [ ] Measure Metal pipeline occupancy and dropped draws across track and vehicle changes. Exercise the 4,096-pipeline limit with a reduced-capacity test before choosing an eviction policy.
- [ ] Under 4.11 (#77), measure full pipeline-cache scan depth and CPU time per draw on memo misses. Compare an indexed lookup only if the scan is material. Verify identical draw counts and output.

## Authored patch and hot-path review

- [ ] Make native AltiVec bulk copies follow the guest-store synchronization protocol for GPU-owned destinations. Exercise an overlapping GPU push and CPU write with the production locking path.
- [ ] Fingerprint the audited fixed-timer function in `tools/patch_frame_step.py` for fresh and already-patched input. Reject a fixture that changes the meaning of r4 while preserving the old anchors.
- [ ] Under 4.11 (#77), measure async Metal batch allocations, copied record bytes, encoder wait and CPU ms/frame. If material, test transferring record-buffer ownership while preserving GPU staging fences, submission order and drain behavior.
- [ ] Under 3.4 (#48), measure Temporal LOD bias evaluations per draw. Test caching by render width and scales and skipping unmipped samplers. Verify sampler keys and output across resize and scene/HUD transitions.
- [ ] Menu pacing now returns early when disabled (#265). Still verify identical interval writes for default and forced pacing and lobby-to-race transitions.

## Development reliability

Review baseline: macOS main at `5a60a65`. B24 remains active.

- [ ] Reuse a generated lift only after PPU, SPU, title patches and audio stages finish. Verify the selected SDK, generator inputs and required outputs.
- [ ] Verify release runtime sources against a clean SDK pin plus tracked overlay. Cover an unrelated edit and an extra source file.
- [ ] Record the exact candidate binary digest, source, flags and PGO profile. Pass its path to play and benchmark checks.
- [ ] Separate game-free fixture tests from checks against the composed generated sources used by the candidate.
- [ ] Require each successful executor handoff to identify its run and commit and produce a fresh result. Cover missing and stale notes.

## Phase 0: hygiene and baseline (first thing)

- [0.4](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/27) Record performance baselines at 720p, 1440p and 4K
- [0.5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/28) Evaluate upgrading to macOS 26 for MetalFX and Metal 4
- [0.6](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/88) Test automation: use in-game AI driver on player vehicle for real gameplay tests

## Phase 1: user-configurable settings

- [1.5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/33) Expand graphics settings and anti-aliasing options
- [1.6](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/73) Audio output setting (Auto/Stereo/5.1/7.1) and multichannel passthrough
- [1.7](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/75) Apply all graphics settings without restarting

## Phase 2: Apple GPU (TBDR) optimizations and quality

- [2.3](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/39) Use memoryless MSAA where only resolved output is needed
- [2.5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/41) Translate RSX half-precision shader math to native FP16
- [2.8](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/44) Extend draw distance controls to stones and small props
- [2.12](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/71) Sharpen the boost gauge and remaining soft HUD elements at 4K
- [2.13](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/84) 4K GPU budget - native MSAA by default and the remaining full-res passes
- [`2.14`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/113) Improve track visual quality (ground, side mountains and rocks)

## Phase 3: MetalFX

- [3.4](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/48) Add MetalFX Temporal with per-object motion vectors (milestone a done: uses the game's motion buffer; next: reactive mask, no CPU wait, temporal before post FX)
- [3.5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/49) Add optional MetalFX frame interpolation with HUD separation
- [`3.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/112) Evaluate upscaling methods and add user-selectable upscaler options

## Phase 4: CPU toward 120 FPS

- [4.0](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/50) Refresh CPU benchmarks and thread profiles
- [4.11](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/77) Render thread at 100% limits FPS in races: cut per-draw CPU cost (follow-ups: [`#174`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/174) dropped; Rank 1 encoder-state reuse dropped)
- [4.9](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/51) Profile and optimize SPU jobs on the main thread's critical path (follow-ups: [`#192`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/192) `MOTORSTORM_JOB_ARITHMETIC` dropped, see [`#239`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/239))
- [4.10](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/52) Investigate Havok synchronization waits (in progress)
- [4.2](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/54) Tune thread priority and core placement for SPU and Havok
- [4.3](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/55) Run queued jobs on the main thread while it waits
- [4.6](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/58) Profile hot PPU vector routines for native NEON rewrites
- [4.7](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/59) Cache indirect PPU calls at each call site
- [4.8](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/60) Whole-program NV reload elimination shipped in PR `#519`. The umbrella issue remains open.

## Phase 4b: real-time menus at Unlimited (user priority: above Phase 5)

- [4b.1](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/61) Keep menu and vehicle select timing real-time at Unlimited (M18 failed: menus at 120 FPS still too fast)

## Phase 5: true HDR and frame generation (discuss with the user next)

- [5.1](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/62) Add HDR output and preserve highlights in tone mapping
- [5.2](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/63) Evaluate MetalFX frame generation latency, artifacts and pacing
- [5.3](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/64) Evaluate late camera reprojection for input responsiveness
- [5.4](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/87) Study Driveclub visual and rendering improvements for opt-in MotorStorm options
- [`5.5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/115) Integrate port settings into MotorStorm’s native in-game Settings UI
- [`5.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/116) Add cheats and sandbox options (unlock tracks, cars and paints, unlimited boost, and screen dirt/rain toggles)
- [`5.7`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/117) Support DLC and custom multiplayer maps from other versions
- [`5.8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/132) Build a GitHub Pages website and one-command drag-and-drop installer (`/Applications/MotorStorm.app`)

## Docs

- [`Docs`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/114) Maintain a versioned per-function recompilation and patch ledger (instructions, registers and quirks)
