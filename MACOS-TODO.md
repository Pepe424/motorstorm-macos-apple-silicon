# MotorStorm macOS: open work (index)

Details, history and results live in GitHub issues
(https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues); this file
only lists what is open, so it stays small. Every item is mandatory (user
decision, 2026-12-09). Rules: `AGENTS.md` §8. Build/benchmark: `MACOS-SUMMARY.md`.

Standard verification unless an issue says otherwise: `tools/perf/bench.sh
<name> 4k` and `cpu`, two runs each, idle machine; correctness = race to the
HUD, menus, an overboost wreck, Quit Race, a second race; pixel-diff frame
dumps where rendering changes.

## Execution Plan (in order)

1. **Step 0 — DONE.** [0.7](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/97) completed. Stage 1 is next.
2. **Stage 1 — Stutters & User-Reported Bugs:** [`B18`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/83) (`.msl` boot shader pre-warm to stop mid-race stutters), [`B21`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/99) (ego vehicle shadow around wheels & undercarriage), [`B20`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/98) (in-game audio & music volume sliders ignored), then [`B16`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/81), [`B15`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/80), [`B11`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/74), [`B5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/21) legs, [`B1`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/17), [`4b.1`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/61).
3. **Stage 2 — Visual Polish:** [`2.12`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/71) (boost gauge & soft HUD elements at 4K + shadow edge PCF), [`2.8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/44) (prop draw distance).
4. **Stage 3 — Performance (CPU -> 120 FPS, 4K GPU -> locked 60+):** [`4.11`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/77) (per-draw RSX render-thread cost), [`B8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/68) (4K dusty FPS drop), [`2.13`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/84) (4K GPU budget), [`2.9b`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/36) (direct MSAA composite), [`2.3`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/39) (memoryless MSAA), [`2.5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/41) (native FP16), [`4.9`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/51) / [`4.10`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/52) / [`4.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/58)–[`4.8`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/60).
5. **Stage 4 — Automation & Phase 5:** [`0.6`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/88) (AI driver gameplay tests), [`3.4`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/48) / [`3.5`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/49), [`5.1`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/62)–[`5.4`](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/87) (HDR, Frame Gen, Driveclub study).

*(Awaiting user `M20` #93 play-test for View Options feel + `M10/M12/B10/B9/B12` checks.)*

## Manual tests pending (user)

Launch: `cd ~/Developer/motorstorm-worktrees/macos && ./tools/play-1080p60.command`.
The user reports results; a pass closes the issue (and its fixed item), a
failure reopens or creates a bug.

- [M1](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/1) Manual test - Race flow, textures and particles after CPU changes
- [M2](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/2) Manual test - Menu and vehicle select speed at Unlimited
- [M3](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/3) Manual test - Real-time race countdown and lap times at Unlimited
- [M5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/4) Manual test - Flicker or stale images with 4K MSAA
- [M6](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/5) Manual test - GPU bandwidth, bottlenecks and overdraw in Xcode
- [M7](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/6) Manual test - Bloom, heat haze, reflections and HUD with 4K MSAA
- [M8](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/7) Manual test - Particles, exposure and menus with 4K MSAA
- [M9](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/8) Manual test - 10-bit gradients, colors and texture bias availability
- [M10](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/9) Manual test - MetalFX Spatial image quality, HUD and FPS
- [M11](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/10) Manual test - Motion blur grain on dirt at 1440p and 4K
- [M12](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/11) Manual test - Sharper HUD and menu text, edges and glows
- [M13](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/12) Manual test - Tearing and refresh rate with VSync at Unlimited
- [M14](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/13) Manual test - Extended detail distance, preset persistence and feel
- [M15](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/14) Manual test - Boost feel and race timing at 60 FPS and Unlimited
- [M17](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/65) Manual test - Dust and smoke edges around cars at 1080p and 4K
- [M18](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/66) Manual test - Menu and vehicle-select animation speed at Unlimited
- [M19](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/67) Manual test - MetalFX Temporal image quality while racing
- [M4](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/16) Manual test - Graphics settings persistence after restart
- [M20](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/93) Manual test - Far (2x) Detail Distance, Motion Blur %, and Field of View

## Bugs

- [B1](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/17) Fix the vehicle sinking into the ground in wreck scenes
- [B4](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/20) Reduce coarse motion blur grain at high resolutions
- [B5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/21) Fix blocky dust and particle edges against cars and terrain (improved; M17 partial fail: artifacts around rider legs)
- [B6](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/22) Investigate apparent race speedup during boost
- [B8](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/68) Find the 45-55 FPS drop at 4K in crowded, dusty races
- [B9](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/69) Fix vehicles and riders covered in mud at the race start
- [B10](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/72) Fix vehicles not drawn in a race (fixed: surface eviction restored; awaiting play-test)
- [B11](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/74) Fix mud and smoke particles (dust is fixed)
- [B12](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/76) Fix colour banding (lines) in the sky (sky dither added, awaiting user check)
- [B13](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/78) Engine unit test compiles again (`tools/test_rsx_draw_engine.sh`); 31 older checks fail, see B16
- [B14](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/79) Surface/zeta eviction follow-ups (display buffers pinned; Vulkan snapshot handle open)
- [B15](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/80) Draws into the 4096x4096 B8 track map are dropped (self-sampling feedback off; opt-in path costs 3x FPS)
- [B16](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/81) Upstream draw-engine fixes missing from our rsx_draw_engine.c (scissor, polygon offset, tiling, AA reuse/WPOS)
- [B18](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/83) Boot shader pre-warm loads nothing (`.mslcache` vs `.msl` mismatch; causes race stutters)
- [B19](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/85) FPS drops to ~24 when stuck
- [B20](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/98) In-game Settings audio and music volume sliders have no effect
- [B21](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/99) Ego vehicle shadow artifacts around wheels and undercarriage
- [4.12](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/86) Split the RSX render thread into FIFO decode and draw translation/encode threads (paused after M0/M0b/design/M5a + #89–#92 fixes: FIFO parse only 9.8% active, Main PPU 11.04 ms/f + GPU 9.89 ms/f cap headroom; Boundary B & Mode 2 on hold)

## Phase 0: hygiene and baseline (first thing)

- [0.4](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/27) Record performance baselines at 720p, 1440p and 4K
- [0.5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/28) Evaluate upgrading to macOS 26 for MetalFX and Metal 4
- [0.6](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/88) Test automation: use in-game AI driver on player vehicle for real gameplay tests
- [0.7](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/97) **DONE.** Adopted `WORKFLOW.md` v3 and lessons from `novadeck` and `AnyPS5`, added orchestrator hard rules to `AGENTS.md` and aligned `macos/dev`, added `run_task.py` flags `--add-dir`, `--allow-tools`, and `--orchestrator-usage`, and added the size ratchet.

## Phase 1: user-configurable settings

- [1.5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/33) Expand graphics settings and anti-aliasing options
- [1.6](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/73) Audio output setting (Auto/Stereo/5.1/7.1) and multichannel passthrough
- [1.7](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/75) Apply all graphics settings without restarting

## Phase 2: Apple GPU (TBDR) optimizations and quality

- [2.9b](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/36) Sample MSAA scene color directly in the composite shader
- [2.3](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/39) Use memoryless MSAA where only resolved output is needed
- [2.5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/41) Translate RSX half-precision shader math to native FP16
- [2.8](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/44) Extend draw distance controls to stones and small props
- [2.12](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/71) Sharpen the boost gauge and remaining soft HUD elements at 4K

## Phase 3: MetalFX

- [3.4](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/48) Add MetalFX Temporal with per-object motion vectors (milestone a done: uses the game's motion buffer; next: reactive mask, no CPU wait, temporal before post FX)
- [3.5](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/49) Add optional MetalFX frame interpolation with HUD separation

## Phase 4: CPU toward 120 FPS

- [4.0](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/50) Refresh CPU benchmarks and thread profiles
- [4.11](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/77) Render thread at 100% limits FPS in races: cut per-draw CPU cost
- [4.9](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/51) Profile and optimize SPU jobs on the main thread's critical path
- [4.10](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/52) Investigate Havok synchronization waits
- [4.2](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/54) Tune thread priority and core placement for SPU and Havok
- [4.3](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/55) Run queued jobs on the main thread while it waits
- [4.6](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/58) Profile hot PPU vector routines for native NEON rewrites
- [4.7](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/59) Cache indirect PPU calls at each call site
- [4.8](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/60) Remove unused register writes from lifted PPU code

## Phase 4b: real-time menus at Unlimited (user priority: above Phase 5)

- [4b.1](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/61) Keep menu and vehicle select timing real-time at Unlimited (M18 failed: menus at 120 FPS still too fast)

## Phase 5: true HDR and frame generation (discuss with the user next)

- [5.1](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/62) Add HDR output and preserve highlights in tone mapping
- [5.2](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/63) Evaluate MetalFX frame generation latency, artifacts and pacing
- [5.3](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/64) Evaluate late camera reprojection for input responsiveness
- [5.4](https://github.com/Pepe424/motorstorm-macos-apple-silicon/issues/87) Study Driveclub visual and rendering improvements for opt-in MotorStorm options
