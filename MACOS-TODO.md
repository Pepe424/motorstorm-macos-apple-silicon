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
2. **Stage 1 — Stutters & User-Reported Bugs:** Fixes and diagnostics landed for [`B23`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/103), [`B22`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/96), [`B21`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/99), [`B24`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/108), [`B25`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/109), [`B26`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/110), [`B27`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/118), [`B15`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/80), [`B16`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/81) Part 2, [`B11`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/74), [`B5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/21), and [`1.10`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/111) (installed in 2026-12-23 Wave C PGO `4121f7e`) and moved to Manual tests pending (user). B20 (#98), B28 (#123), #119, #126, #134, #147, and #152 are closed; [`B1`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/17) is paused awaiting RPCS3 upright bike wreck reference ([`#145`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/145)). Active next: [`1.9`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/105), [`4b.1`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/61), [`B24`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/108) remaining ([`#148`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/148), [`#149`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/149)), [`#193`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/193), [`#199`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/199), [`#210`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/210), [`Docs`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/114), [`#121`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/121), [`#129`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/129), [`#130`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/130), [`#131`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/131), [`#137`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/137), [`#138`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/138), [`#140`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/140), [`#142`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/142), [`#143`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/143), [`#144`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/144), [`#145`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/145).
3. **Stage 2 — Visual Polish:** [`2.12`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/71) / [`#181`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/181) (boost gauge & soft HUD elements at 4K + shadow edge PCF), [`2.8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/44) (prop draw distance), [`2.14`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/113) (track visual quality).
4. **Stage 3 — Performance (CPU & QHD -> 120 FPS [`<= 8.33 ms/f`], 4K GPU -> locked 60+):** Wave C PGO (`#141` closed, `#36` Outcome B, `#180`, `#197`, `#198` landed -> `93.50` FPS CPU, `65.64` FPS 4K at `1.5x` particles, `58.75` FPS 4K at native 4K particles). Active next: [`#215`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/215) (native 4K particle cost), [`#209`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/209) (depth-twin `PixelFormatView`), [`#191`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/191) (constant-target SPU `bid`/`bie`), [`#192`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/192) (`MOTORSTORM_JOB_ARITHMETIC`), [`#171`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/171) / [`#211`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/211) (`0x1E9C` VP uploads), [`4.11`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/77), [`B8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/68), [`2.13`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/84), [`2.3`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/39) (memoryless MSAA), [`2.5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/41) (native FP16), [`4.9`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/51) / [`4.10`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/52) / [`4.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/58)–[`4.8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/60).
5. **Stage 4 — Automation & Phase 5:** [`0.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/88) (AI driver gameplay tests), [`3.4`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/48) / [`3.5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/49), [`5.1`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/62)–[`5.4`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/87) (HDR, Frame Gen, Driveclub study), [`3.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/112), [`5.5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/115), [`5.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/116), [`5.7`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/117), [`5.8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/132).

*(Remaining user play-tests: `M2, M6, M9, M10, M11, M13, M17, M18, M19` + Stage 1 fixes checklist.)*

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

- [`B23`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/103): L2 Grizzly saturation and sRGB colors (and dimmed track/MotorStorm logos after Quit Race).
- [`B28`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/123) *(closed — verify in play)*: Motion Blur at `150%` while paused and driving (check mud/sign stripes gone).
- [`B25`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/109): L3 FPS and canyon mud ruts (and overcast darkness vs RPCS3).
- [`B24`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/108): slow-frame clamp, steering feel, `F3` scaling (and 30 Hz vs 60 Hz RPCS3 parity).
- [`B22`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/96): steady 4K racing stutters after first track warmup (also check `#197` SPURS inline admission for any hitches).
- [`#126`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/126) *(closed — verify in play)*: AERIAL menu movie playback (no runaway log).
- [`B15`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/80): tyre ruts deepening as cars drive (`RSX_B8_SURFACE_FEEDBACK=1` already default).
- [`B21`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/99) / [`B26`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/110): if ego wheel ghost or canyon ground stripes still appear, note whether seen while driving or only when paused (pass-dump trigger ready).
- [`B27`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/118): ego dust lighting vs terrain (RPCS3 reference check).
- [`B16`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/81) / [`B5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/21) / [`B11`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/74) / [`#215`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/215): check 4K point sprites, bike rider legs & ego vehicle silhouettes in dust/mud/smoke — compare default native 4K particles (`58.75` FPS) vs `RSX_METAL_PARTICLE_MAX_SCALE=1.5` bilateral mode (`65.64` FPS).
- [`1.10`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/111): verify default macOS username and custom player name override.

## Bugs

- [#148](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/148) Trace vehicle timing and verify steering, boost heat and jump parity (intro flyby state-0 scaled in PR #151; X+R2 launch diff ruled `scan_bodies()` artifact; isolated-save boost/steering/jump probes open)
- [#149](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/149) Audit Havok SPU constraint task (hkspursconstraint.elf) zero-fill DMA/arena 30 Hz inputs for runtime divergence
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
- [B22](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/96) Racing stutters and lower FPS (translator-specific shader cache isolation landed in #133, awaiting user play-test)
- [B23](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/103) L2 Grizzly gamma and dimmed logos after Quit Race (sRGB layer fix landed in #122, awaiting user play-test)
- [`B24`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/108) FPS-dependent physics, jumping and boost plus dropped left steering (#147 EMA, 30 Hz F3 hook, <30 FPS bound, flyby state-0 scaling, cap-switch/gap EMA reset, and `cellPad.c` single-lock fix landed in #150/#151/#153; boost/steering/jump & RPCS3 parity open)
- [`B25`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/109) L3 darkness and low FPS (1024–4096 B8 async rut maps landed: L3 4K rose from 38.4–39.4 to 56.0–58.8 FPS; RPCS3 overcast check open)
- [`B26`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/110) Ground rendering bug in race (pass-dump mip/sampler logging landed; awaiting user repro and capture)
- [`B27`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/118) Ego dust stays uniformly light across terrain and lighting (shader uses vertexColour + auto-exposure; RPCS3 check open)
- [`#121`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/121) RSX surface eviction drops GPU contents without guarded write-back
- [`#129`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/129) `cellAudioSetPortLevel` (NID `0x56DFE179`) is unimplemented in the vendor runtime
- [`#130`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/130) Menu movies play ~10% slow (27 pictures/s vs 29.97; guest menu runs at 54–55 FPS)
- [`#131`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/131) macOS boundary checks cannot run because `build/macos-stable/source` is missing
- [`#142`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/142) `wreck_capture` menu cursor / OCR check misses target state
- [`#143`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/143) Detached tyre falls through ground in wreck scenes
- [`#144`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/144) `MOTORSTORM_NATIVE_JOBS=0` still registers WWS SPU overlays (`getenv != NULL` presence check)
- [`#145`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/145) RPCS3 upright bike wreck reference check on Ticket #01 (follow-up for `#17`)
- [`#181`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/181) HUD Catmull-Rom upscaler applied to boost-gauge threshold ramp and alpha-test mask textures
- [`#193`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/193) Bench harness: ~40% of `bench.sh cpu` runs rejected for `WRONG WAY` at normal race clock (56.6 s)
- [`#199`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/199) `bench.sh`: RSX FPS `avg_ms`/`p95_ms`/`max_ms` always `0.00` with minimized window
- [`#209`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/209) `#180` depth-twin `PixelFormatView` likely costs 2–5% 4K FPS (lossless compression)
- [`#210`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/210) Staged bench binaries (`MotorStormRecomp-<variant>`) evade `pgrep -x MotorStormRecomp` guard
- [`#211`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/211) `#171` binary hits `WRONG WAY` at race clock ~56.6 s in 6 of 7 bench runs
- [`#215`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/215) Native 4K particles (`#139`) cost ~6.9 FPS (−10.5%) and deeper lows at 4K
- [`#218`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/218) Fallback depth `s_depth` lacks `ShaderRead`/`PixelFormatView` for MSAA import (latent)
- [`#219`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/219) Depth snapshots allocate a new chain-size texture each frame (4K particles)
- [4.12](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/86) Split the RSX render thread into FIFO decode and draw translation/encode threads (paused after M0/M0b/design/M5a + #89–#92 fixes: FIFO parse only 9.8% active, Main PPU 11.04 ms/f + GPU 9.89 ms/f cap headroom; Boundary B & Mode 2 on hold)

## Runtime review follow-ups

- [ ] Measure Metal pipeline occupancy and dropped draws across track and vehicle changes. Exercise the 4,096-pipeline limit with a reduced-capacity test before choosing an eviction policy.
- [ ] Under 4.11 (#77), measure full pipeline-cache scan depth and CPU time per draw on memo misses. Compare an indexed lookup only if the scan is material. Verify identical draw counts and output.

## Authored patch and hot-path review

- [ ] Make native AltiVec bulk copies follow the guest-store synchronization protocol for GPU-owned destinations. Exercise an overlapping GPU push and CPU write with the production locking path.
- [ ] Fingerprint the audited fixed-timer function in `tools/patch_frame_step.py` for fresh and already-patched input. Reject a fixture that changes the meaning of r4 while preserving the old anchors.
- [ ] Under 4.11 (#77), measure async Metal batch allocations, copied record bytes, encoder wait and CPU ms/frame. If material, test transferring record-buffer ownership while preserving GPU staging fences, submission order and drain behavior.
- [ ] Under 3.4 (#48), measure Temporal LOD bias evaluations per draw. Test caching by render width and scales and skipping unmipped samplers. Verify sampler keys and output across resize and scene/HUD transitions.
- [ ] Under 1.9 (#105), return early when menu pacing is disabled, before calculating the 60 FPS interval. Verify identical interval writes for default and forced pacing and lobby-to-race transitions.

## Development reliability

Review baseline: macOS main at `5a60a65`. B24 remains active.

- [ ] Make benchmarks fail on driver failure, early game exit, or an incomplete sample window. Test a truncated run containing valid FPS samples.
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
- [1.9](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/105) Frame rate & VSync rework: Match Display (VSync), independent toggle & truly unlimited FPS
- [`1.10`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/111) Allow setting the player name (defaults to the macOS username; landed in PR `#212`, awaiting user play-test)

## Phase 2: Apple GPU (TBDR) optimizations and quality

- [2.9b](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/36) Sample MSAA scene color directly in the composite shader (Outcome B twin-tap landed in PR `#213`)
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
- [4.11](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/77) Render thread at 100% limits FPS in races: cut per-draw CPU cost (follow-ups: [`#171`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/171), [`#174`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/174))
- [4.9](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/51) Profile and optimize SPU jobs on the main thread's critical path (follow-ups: [`#191`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/191) constant-target `bid`/`bie`, [`#192`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/192) `MOTORSTORM_JOB_ARITHMETIC`)
- [4.10](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/52) Investigate Havok synchronization waits
- [4.2](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/54) Tune thread priority and core placement for SPU and Havok
- [4.3](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/55) Run queued jobs on the main thread while it waits
- [4.6](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/58) Profile hot PPU vector routines for native NEON rewrites
- [4.7](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/59) Cache indirect PPU calls at each call site
- [4.8](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/60) Remove unused register writes from lifted PPU code
- [`4.13`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/141) Fresh Clang PGO retrain after Stage 1 bugfixes and Stage 3 (`4.11`) *(closed 2026-12-23: Wave C PGO `4121f7e` installed)*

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
