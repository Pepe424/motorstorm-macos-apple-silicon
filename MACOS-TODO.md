# MotorStorm macOS: TODO plan

Every item is mandatory (user decision, 2026-12-09). Context, rules and how to
build and benchmark: `MACOS-SUMMARY.md`. Tick items here as they land and
record the measured result next to them; commit the update with the work.

Paths are relative to the repo root; `vendor/` means `vendor/ps3recomp/`.
Impact numbers marked (est.) are expectations from profiles, not measurements.

Standard verification unless stated otherwise:
- `tools/perf/bench.sh <name> 4k` and `tools/perf/bench.sh <name> cpu`, two
  runs each, same race point, machine idle (check `uptime`).
- Correctness: a race to the HUD, menus, an overboost wreck, Quit Race, and a
  second race; frame dumps compared by pixel diff where rendering is touched.

## Manual tests pending (user)

Things only the user can check: play feel, visuals, Xcode UI. An item stays
here, with its TODO number, until the user reports it passes; then move the
result into `MACOS-SUMMARY.md` (History) and delete it here. A failure goes
back into its phase as an open item.

Launch: `cd ~/Developer/motorstorm-worktrees/macos && ./tools/play-1080p60.command`
(runs `build/game/MotorStormRecomp`).

- [ ] M1 (4.4, 4.5) Native copy + NEON vperm, in `build/game` since
  2026-12-09. Expect no visible change: race to the HUD, menus, an overboost
  wreck (fire), Quit Race, a second race. Look for wrong textures, broken
  particles, crashes.
- [ ] M2 (`0f9a7a1`) Menus and vehicle select at Unlimited: speed should match
  60 FPS (menus are paced); races still run at full frame rate.
- [ ] M3 (`frame_vblanks` default 2 on macOS) Race speed at Unlimited
  (`MOTORSTORM_VBLANK_HZ=240`): countdown and lap times in real seconds, same
  as at 60 FPS.
- [ ] M5 (2.1 fix, `s_eng_msaa_synced`) MSAA on at 4K: look for stale or
  flickering images where the game reuses the scene (reflections, heat
  haze, motion blur, mirrors, pause/replay screens, crash camera). If seen,
  retry with `RSX_METAL_MSAA_KEEP=0` and report which one fixes it.
- [ ] M6 (2.1, optional) Open a GPU capture in Xcode for bytes / limiter /
  overdraw per pass: run with `MTL_CAPTURE_ENABLED=1
  PS3RECOMP_METAL_GPU_TRACE=~/Developer/motorstorm-work/traces/gpu/race.gputrace
  PS3RECOMP_METAL_GPU_TRACE_AFTER=150`, then open the file in Xcode.
- [ ] M7 (2.2, 2.4) 4K with MSAA: bloom/glow, heat haze, car reflections
  (cube map) and the HUD look as before. Switches if something is off:
  `RSX_METAL_DEPTH_DUMMY=0`, `RSX_METAL_HOIST_SNAPSHOTS=0`,
  `RSX_METAL_EARLY_ANYWHERE=1`; report which one fixes it.
- [ ] M8 (2.9, 2.10) 4K with MSAA: soft particles / dust and smoke edges
  against geometry (they read depth), exposure changes entering shade
  (auto-exposure readback), menus and pause screen after a race. Switches:
  `RSX_METAL_MSAA_DIRECT=0`; `RSX_METAL_MSAA_KEEP=0` (also restores the
  flush at present).
- [ ] M9 (2.6) View > 10-bit Output on, restart: sky gradients and dark
  fog should band less (look at the window, not a screenshot of the game
  surface); colours unchanged. Texture LOD Bias needs macOS 26 (greyed out
  on 15).
- [ ] M10 (3.1-3.3) View > Upscaler > MetalFX Spatial 67%, restart: race
  image a little softer than native, HUD/timer sharp; menus, vehicle
  select, pause, results and replays look right (menus are upscaled whole);
  no flicker on the HUD. Compare FPS with Off.
- [ ] M11 (B4) Noise: drive fast on dirt (motion blur) at 1440p/4K; the grain
  in blurred ground should be fine, not blotchy. If it is unchanged, compare
  with `RSX_METAL_FINE_NOISE=0` and describe where the noise is.
- [ ] M12 (2.7) HUD/menu text with View > Sharper HUD Text on vs off; look
  for halos or broken HUD elements (needle, map, boost bar). Since
  `a99e37fb` (user: timer, boost squares, POS, language and pause menu
  text still soft): glyph edges are re-thresholded; check that text is
  crisper and that curves don't look jagged, glows stay soft.
- [ ] M13 (B3) Unlimited cap with View > VSync on: no tearing; FPS up to the
  display refresh. With VSync off tearing returns (expected).
- [ ] M14 (B2) Set View > Detail Distance to Extended, restart and compare
  grass and ground detail at the same spot in a race. Check stones and other
  small props on a denser track. Choose Original and restart again to confirm
  the saved preset restores the stock range. Check an overboost wreck and
  report how Extended feels in play.
- [ ] M15 (B6) Boost feel: race once at the 60 FPS cap and once at
  Unlimited, boosting a lot. Does the game still look faster while boosting,
  and in which mode? Time the whole race with a phone stopwatch; it should
  match the HUD race time within ~0.5 s.
- [ ] M16 (B7) Audio: race with loud engines, boost and a crash at your usual
  system volume. No crackle/distortion; loudness similar to other games.
  If a Volume option exists, try each step.
- [ ] M4 (1.1-1.3) Settings resolver: no visible change. MSAA, anisotropic
  filtering and FXAA from the menu bar still take effect after restart.

## Bugs

- [ ] B1 Crash (wreck) scene: the player's vehicle is drawn partly sunk into
  the ground (user report, 2026-12-09). Find out whether it is depth
  (precision / MSAA depth transfer / depth resolve, compare with
  `RSX_METAL_NATIVE_MSAA=0` and `RSX_METAL_MSAA_KEEP=0`), the wreck camera's
  projection, or physics position (vehicle actually placed low: timing /
  `motorstorm_fixed_delta` at high FPS; compare at 60 FPS cap). Get a frame
  dump of a wreck at 60 and Unlimited first. Verify: user play-test (M-list).
- [x] B2 GroundRush Detail Distance. View > Detail Distance offers Original
  (1×, default) and Extended (1.5×), applied after restart. Production Grizzly
  screenshots show farther grass with Extended (slight camera yaw difference).
  Two 18-sample runs per preset averaged 62.05 / 63.33 FPS at 4K max and
  75.83 / 75.94 FPS at 720p CPU (Original / Extended, minimized, muted,
  Unlimited). Extended at the 60 FPS cap reached the race HUD, then Pause,
  Quit Race, Yes, Play and the Coyote Rage 3-lap HUD. Preset persistence, a
  denser track, overboost wreck and play feel remain in M14. Broader stone
  and small-prop LOD coverage remains open in 2.8.
- [x] B3 Done (2026-12-10): the user's play log ran the Unlimited cap
  throughout (~60 FPS, vsync off), so "tearing at 60" was the frame rate,
  not the 60 cap. View > "VSync (No Tearing)" (default on, live,
  `GraphicsVSync`, env `PS3_VSYNC`) keeps displaySync on at Unlimited too:
  no tearing, FPS stops at the display refresh (120 Hz built-in screen).
  `bench.sh` passes `PS3_VSYNC=0`.
  Old notes: Tearing at the Unlimited cap (user report): parts of the image
  update at different times. Unlimited turns vsync off by design
  (`displaySyncEnabled = NO`). Options: a vsync'd "Unlimited" that keeps
  game speed and renders as fast as possible but presents the newest frame
  on vblank (CAMetalLayer with 3 drawables, or a present thread); or tell
  users to use the 60 cap / match the display (120 Hz ProMotion). Decide
  with the user.
- [ ] B4 Likely fixed (2026-12-10), waiting for M11. User: noise with every
  setting (aniso, MSAA, CAS on/off). Cause found: the composite jitters its
  blur taps (motion blur) with a 32x32 R8 noise tile addressed in guest
  pixels, so at render scale k each noise texel covers k x k pixels and
  shows as coarse grain. Fix: 32x32 R8 guest textures are stored k times
  finer, filled from the game's own values by hash (`s_eng_noise_k`,
  `RSX_METAL_FINE_NOISE=0` disables).
  Old notes: Noise in the image (user report, 2026-12-10). Candidates: CAS
  sharpening, FXAA on top of MSAA, MetalFX Spatial sharpening, the game's
  own film grain / dithering. Bisect with the View menu (sharpening off,
  FXAA off, upscaler off) and frame dumps; ask the user which settings were on.
- [ ] B5 Blocky square edges around dust / particles against the car and
  ground (user screenshot 2026-12-10, `~/Desktop/Screenshot 2026-12-10 at
  8.43.53.png`): the game renders particles into a low-resolution buffer
  (the 960x540 passes with their own depth resolve) and composites it with
  a depth test against the full-resolution scene, so the low-res depth
  shows as blocks at 4K. Fix: scale that buffer with the render scale too
  (`eng_scales` decides which guest sizes scale), or a depth-aware
  (bilateral) upsample in its composite.
  Tried 2026-12-10: an extra scale (2x, 4x) for every quarter-size RGBA8
  colour/depth target (pass dump: pass 159 = depth downsample + 7 soft
  particle draws into 320x180, pass 160 packs colour + low-res depth for
  the composite's t4) made the dust disappear entirely and shifted colours
  (two other 320x180 RGBA8 buffers feed the composite's t5 / exposure).
  Something addresses those surfaces in guest texels. Next: read the
  pass 159/160 and composite shaders (RSX_ENGINE_SHADER_DUMP) and scale only
  0x02A59400 / its zeta / 0x02AC9C00, or do a depth-aware upsample instead.
- [ ] B6 "When I boost, the whole race incl. opponents runs faster" (user
  report, 2026-12-10). Measured, no timing bug found: in
  `~/Developer/motorstorm-work/boost-clock` (Grizzly, scripted
  throttle/boost windows, HUD clock read by OCR vs host time) the race clock
  advanced 1.000 / 0.999 s per real second in boost windows at Unlimited and
  1.001 at the 60 FPS cap (throttle windows 1.000-1.006). An instrumented
  build (`diagnostic/main.cpp`, logs `motorstorm_fixed_delta` per timer)
  showed applied/real game time ~1.0 through the race, with short
  +-10-19% swings over 0.25 s from the 1/8 dt smoothing when FPS changes
  (timer calls per 0.25 s rose from ~15 to ~20 while boosting). The
  0.2-0.5x windows in both runs were the game's own slow-motion wreck
  camera. Likely perception: boost FOV/blur, FPS rising during boost,
  opponents' catch-up AI. Close after M15; if the user still sees it,
  record a video with a stopwatch and compare at 60 vs Unlimited.
- [ ] B7 Fixed (2026-12-10, runtime `76cd1076`), waiting for M16. User:
  audio too loud and distorted, "like a hi-fi turned up too far". Cause,
  measured with `AUDIO_WAV` over a 70 s Grizzly race: the runtime offered
  7.1, so MotorStorm mixed 8 channels; the stereo fold peaked at 3.7x full
  scale and CoreAudio hard-clipped 14.7% of samples. Fix
  (`libs/misc/cellAvconfExt.c`, `libs/audio/cellAudio.c`, macOS only):
  offer only stereo (the game then configures 2 channels with the PS3
  downmixer; mix RMS 0.69 -> 0.34, still peaks ~2x), plus a peak limiter
  on the final mix (instant attack, 100 ms release, ceiling 0.97). Result:
  peak 0.97, no samples above 1.0, RMS 0.30. A/B: `PS3_AUDIO_CHANNELS=8`
  (old 7.1 offer), `PS3_AUDIO_LIMIT=0`. Recordings in
  `~/Developer/motorstorm-work/b7` (`ch8.f32` old, `ch2.f32`, `fix.f32`).
  Not done: a Volume menu option (not needed so far; add if M16 says it is
  too quiet or too loud).

## Phase 0: hygiene and baseline (first thing)

- [x] 0.1 Commit `PS3RECOMP_METAL_WINDOW` and always_inline memory accessors
  (`6fe73e8`). Built, not benchmarked.
- [x] 0.2 Measured with 0.3/4.4/4.5 (combined, MACOS-PERF-BACKLOG.md 2026-12-09):
  CPU-bound 75.3 -> 78.4 FPS. Benchmark 0.1 against the previous PGO build.
  Files: `tools/perf/bench.sh`. Depends on 0.1. Impact +3-5% CPU (est.), L/L.
  Verify: bench both modes; `thread_self.py` no longer lists `vm_*_mm`.
- [x] 0.3 Done: profiles/2026-12-09-cpu720-race.profdata. PGO retrain on a CPU-bound race: 720p render, Unlimited, 60 s in race
  (replaces the 4K 7.8 FPS profile). Store the .profdata in
  `~/Developer/motorstorm-work/profiles/` and note its path in MACOS-SUMMARY.md.
  Files: `tools/build_macos_1080p60.sh` (`BUILD_DIR`, `PGO_PROFILE`,
  `EXTRA_FLAGS`), `port/cli_main.cpp` (SIGTERM flush). Depends on 0.1.
  Impact +1-2% (est.), L/L. Verify: bench both modes against 0.2.
- [ ] 0.4 Baseline table: 720p, 1440p, 4K max: median/p95 frame time, min FPS,
  GPU busy. Record in `MACOS-PERF-BACKLOG.md`. Depends on 0.3. L/L.
- [ ] 0.5 Decide on the macOS 26 upgrade (user is willing). Needed for MetalFX
  frame interpolation (3.5) and Metal 4. Before upgrading: push everything,
  note Xcode / Metal toolchain versions, re-run 0.4 after the upgrade (OS
  scheduling and the Metal compiler change the numbers).

## Phase 1: user-configurable settings

Existing pattern to extend (`vendor/libs/video/rsx_metal_backend.m`):
`NSUserDefaults` suite (`rsx_macos_prefs`, `rsx_macos_save_pref_string`),
env var wins over the saved value (`*_from_env`), macOS menu-bar submenus;
pure parse/resolve helpers in `vendor/libs/video/rsx_metal_display_layout.h`.

- [x] 1.1 Resolver done (`rsx_metal_settings_resolve`, unit-tested); menus stay
  hand-written until new options land (no conflicts among today's options).
  One settings table (key, env name, parser, default, allowed values,
  capability check, restart-required flag) and one resolver
  `rsx_metal_settings_resolve()`: env, then saved, then default; then the
  compatibility matrix below; one log line per adjusted option. Move the
  existing options onto it (resolution preset, FPS cap, aniso, FXAA, sharpen,
  MSAA, shadow scale). Menus generated from the table.
  Files: `rsx_metal_backend.m` (prefs ~660-860, init ~6010-6060),
  `rsx_metal_display_layout.h`. Depends on 0.1. No FPS change, M/L.
  Verify: unit test of the resolver in `vendor/libs/video/tests/`; existing
  saved prefs still load; env overrides still win.
- [x] 1.2 Done; this Mac (macOS 15.8): MetalFX spatial=1 temporal=1, frame
  interpolation=0, 10-bit=1. Capability probe at start: macOS version,
  `MTLFXSpatialScalerDescriptor supportsDevice:`, temporal scaler support,
  frame interpolator support (macOS 26), 10-bit / extended-range drawable.
  Env switches to force-disable each for testing.
  Files: `rsx_metal_backend.m`. Depends on 1.1. L/L.
  Verify: start log; forced-disable falls back cleanly.
- [x] 1.3 Done; tests in port/tests/test_macos_display_layout.c
  (`sh tools/test_macos_display_layout.sh`). Compatibility matrix and fallbacks (table at the end of this file)
  in the resolver. Depends on 1.1, 1.2. L/M.
  Verify: one unit test per matrix row.
- [x] 1.4 (already present: resolution, MSAA, shadows say "Restart Required";
  FPS cap, aniso, FXAA, sharpen apply live) Restart-required marking for options that resize targets
  (resolution, MSAA, shadows); verify which already apply live.
  Files: menus in `rsx_metal_backend.m`. Depends on 1.1. L/L.
- [ ] 1.5 Options to add (each lands with its feature):
  - Internal render resolution / scale (exists; becomes the MetalFX input
    scale when an upscaler is on).
  - Anti-aliasing: Off, native 2x MSAA (exists), FXAA (exists), SMAA (new post
    pass next to FXAA, `s_eng_fxaa_pso` ~line 3057).
  - 4x MSAA: research item. The game's resolve shaders read exactly 2 samples
    (RSX diagonal 2x packing), so 4x needs our own resolve or shader rewrite;
    document the finding even if infeasible.
  - Anisotropic filtering Off-16x (exists), mip/LOD bias (new, 2.6),
    shadow map scale (exists), 10-bit / HDR output (2.6, Phase 5),
    draw distance / LOD override (research, 2.8).
  - MetalFX upscaler: Off / Spatial / Temporal (Phase 3).
  - MetalFX frame interpolation: Off / On (macOS 26+, Phase 3/5).
  - In-game overlay menu: not needed while the macOS menu bar works; revisit
    for fullscreen use.

## Phase 2: Apple GPU (TBDR) optimizations and quality

- [x] 2.1 Done (scripted, MACOS-PERF-BACKLOG.md "GPU passes at 4K max"):
  `PS3RECOMP_METAL_LABELS=1` + Metal System Trace + `tools/perf/gpu_passes.py`
  give GPU time per pass. Fix found and landed: redundant MSAA imports
  (`s_eng_msaa_synced`), fragment 14.11 -> 13.07 ms/frame; bench +1-5% (noisy,
  load avg high). Items 2-5 and 7 below (bytes, limiter, overdraw, shaders)
  need Xcode: see M5. Original plan: Xcode Metal GPU capture at 4K max (hooks
  `PS3RECOMP_METAL_GPU_TRACE`, `_TRIGGER`, `_AFTER`, `_FRAMES` in
  `rsx_metal_backend.m`). Inspect, in order:
  1. Encoder list and GPU time per pass: shadow passes (4096^2), main MSAA
     scene, particles, post-processing at 4K, MSAA sample transfer
     (`RSXMetalSampleTransfer`), blits/copies, present.
  2. Load and store bytes per attachment.
  3. Memory bandwidth per pass.
  4. Limiter per pass (ALU / texture / bandwidth).
  5. Overdraw (fragment invocations per pixel), particles first.
  6. Encoders and clears per frame.
  7. Ten most expensive shaders.
  Write the findings into `MACOS-PERF-BACKLOG.md`. Depends on 0.4. L/L.
- [x] 2.9 Done for everything except game shaders (2026-12-10): MSAA ->
  packed transfers 5.7 -> 1 per frame. (a) Present syncs only the display
  surface and async readbacks instead of flushing every live target (synchronous
  boundaries still flush all). (b) Our own depth and rg16/b8 colour resolves
  read a live MSAA target in place (`eng_depth_ms_fs`, `eng_color_*_ms`; off:
  `RSX_METAL_MSAA_DIRECT=0`); GPU test `tools/test_metal_depth_ms_resolve.sh`
  checks them bit-exact against the packed path. With 2.10: fragment 11.44 ->
  10.66 ms/frame, `bench.sh 4k` 59.9 -> 63.9 (direct reads alone +1.3 FPS),
  cpu 77.7.
- [ ] 2.9b The last transfer (~0.46 ms/frame at 4K): the game's composite
  shader samples scene colour (#18) before the 1x 4K pass. Needs the shader
  translator to read `texture2d_ms` with manual filtering across the packed
  pair for that binding (pipeline variant per MSAA-bound slot). ~3% for a
  large, risky change: do after Phase 3 unless 4K 60 needs it.
  Original 2.9 text: Remove the remaining MSAA -> packed transfers (5.7 per
  frame, ~2.6 ms at 4K): game shaders sample the packed 2x1 layout, so a
  texture read of the scene forces a full transfer. Sample the MSAA texture
  directly (`texture2d_ms`, manual filtering across the packed pair) in the
  shader translator when the bound texture has a live MSAA twin.
  Files: shader translator (`vendor/libs/video/`), `eng_msaa_sync_to_packed`
  callers. +10-15% at 4K (est.), H/H. Verify: pixel diff, bench 4k, trace.
- [x] 2.10 Re-scoped and done (2026-12-10): skipping a resolve of unchanged
  depth never applies here (per frame the scene depth goes clear, Z, Z, S, Z,
  S with a depth write between every resolve: 0 of 31200 reusable), so the
  saving came from (a) passes that only test depth no longer marking its MSAA
  copy live (per-pipeline `writes_ds`), and (b) resolves reading MSAA depth in
  place (2.9 b), which removed their transfers.
  Note: `tools/test_metal_bias.sh` fails to compile (older than this work:
  calls `eng_encode_draw` with 3 arguments, it takes 4); fix when touching it.
- [x] 2.2 Done in part (2026-12-09): passes whose draws neither test depth
  nor use stencil (post, bloom, final composite, shadow mip chain) get a
  memoryless dummy depth (`eng_depth_dummy`, off: `RSX_METAL_DEPTH_DUMMY=0`);
  the real surface is untouched. Left: DontCare store for depth that is
  cleared before its next read (needs look-ahead across command buffers).
  Original plan: Depth/stencil `storeAction = DontCare` when the surface is not read
  before its next clear; memoryless depth/stencil when used inside one pass
  only. Today every pass stores both.
  Files: `rsx_metal_backend.m` (render-pass setup ~2600-2645, ~4905-4920,
  ~5150-5260; existing liveness `rt_live`/`z_live`), surface tracking in
  `vendor/libs/video/rsx_draw_engine.c`; async batching
  (`RSX_METAL_ASYNC_ENCODE`) may provide the look-ahead. Depends on 2.1.
  +5-10% at 4K (est.), M/M. Verify: capture shows fewer store bytes; pixel
  diff of frame dumps; bench 4k.
- [ ] 2.3 MSAA: memoryless + `MTLStoreActionMultisampleResolve` only where
  the game never samples the multisample surface (it does for its own
  resolve); map which surfaces qualify.
  Files: `vendor/libs/video/rsx_metal_msaa.h`, `eng_msaa_texture` (~4820).
  Depends on 2.1. 0 to +5% (est.), M/H. Verify: pixel diff, bench 4k.
- [x] 2.4 Done (2026-12-09): early submissions (`RSX_METAL_EARLY_RECORDS=512`
  in `port/macos-launch.json`) now cut only after a resolve / colour snapshot
  (cap 4x; old: `RSX_METAL_EARLY_ANYWHERE=1`), and a cube snapshot inside a
  same-target draw run is moved ahead of it (`eng_hoist_snapshots`, off:
  `RSX_METAL_HOIST_SNAPSHOTS=0`). Main MSAA scene 4 -> 2 passes per frame
  with 2 RTs. With 2.2: fragment 13.07 -> 11.44 ms/frame; `bench.sh 4k`
  58.0 -> 59.9 avg (2 runs each; cpu 76.7 -> 77.1, no regression). The
  remaining splits are real dependencies (depth resolves, MSAA -> packed
  transfers: 2.9, 2.10).
  Original plan: Merge consecutive render-pass encoders with the same targets and no
  load in between; audit the 19 `endEncoding` sites.
  Files: `rsx_metal_backend.m`. Depends on 2.1. +2-5% (est.), M/M.
  Verify: encoder count per frame (capture), pixel diff, bench 4k.
- [ ] 2.5 FP16: emit `half` for RSX H-register operations instead of
  `f16tof32` bit packing (closer to RSX precision too). Only if 2.1 shows
  ALU-bound passes.
  Files: `vendor/libs/video/rsx_fp_decompiler.c` (~402-476, ~1554),
  `vendor/libs/video/rsx_shader_msl.cpp`. Depends on 2.1. 0 to +5% (est.),
  M/M. Verify: shader unit tests, pixel diff, bench 4k.
- [x] 2.6 Done (2026-12-10): View menu "10-bit Output (Restart Required)"
  (`GraphicsTenBit`, env `PS3_10BIT`; layer BGR10A2Unorm, blit follows the
  drawable format) and "Texture LOD Bias" (Auto / -1.0 / -0.5 / 0 / +0.5,
  live; `GraphicsLodBias`, env `PS3_LOD_BIAS`). LOD bias uses
  `MTLSamplerDescriptor.lodBias`, which exists only on macOS 26: on 15 the
  menu greys the values out and the resolver drops the bias with a note
  (new cap `lod_bias`, unit-tested). 10-bit at 4K: 64.1 FPS (no cost).
  Original plan: Quality: 10-bit drawable (`MTLPixelFormatBGR10A2Unorm`, now fixed
  `BGRA8Unorm` ~line 6094) with 8-bit fallback; mip/LOD bias option (sampler
  creation next to aniso ~4383; automatic negative bias when an upscaler is
  on). Files: `rsx_metal_backend.m`. Depends on 1.1. ~0 FPS, L/L.
  Verify: sky-gradient screenshots (banding), bench 4k.
- [x] 2.7 Option (a) done (2026-12-10, user's choice): after the HUD split,
  each guest 2D texture the HUD samples is upscaled once to the output
  scale (cap 8192 px since `a99e37fb`; clamped Catmull-Rom, hard edges
  re-thresholded to ~1 output texel; `RSX_METAL_HUD_LOG=1` lists the HUD
  textures on premultiplied colour, mipmaps
  when the source has them), cached per handle, dropped on re-upload, and
  bound for the HUD draws. View > "Sharper HUD Text (Upscaled)" (live,
  `GraphicsHudSharp`, env `PS3_HUD_SHARP`), default on, works with or
  without MetalFX. Result at 4K: crisper outlines, modest; the 720p source
  limits it (option (c) replacement textures for more).
  User report 2026-12-10: the yellow HUD text (timer, lap, position)
  and menu text are not sharp at 4K. They are the game's 720p-era UI
  textures magnified 3x with bilinear filtering; MetalFX does not touch them
  (drawn after the split). Options: a sharper magnification filter for
  guest-texture draws on the display surface (bicubic / Catmull-Rom or a
  smart upscale of the UI atlases once, cached), or replacement textures.
  Facts (pass dump 2026-12-10): HUD draws after the composite sample guest
  DXT5 atlases (1024x128 text, 256x128, 2048x2048 elements) authored for
  720p, magnified 3x at 4K. Shaders go HLSL -> SPIR-V -> MSL
  (`rsx_shader_msl.cpp`); a pipeline does not know it draws HUD. Options:
  (a) pre-upscale each guest texture first used after the HUD split (2-3x,
  cached per handle; bicubic + alpha contrast, or MetalFX on RGB) and bind
  that instead - no shader change, memory cost for the 2048^2 atlas;
  (b) HUD pipeline variants with a sharper sampling function (sharp-bilinear
  or Catmull-Rom) compiled on first use after the split; (c) replacement
  textures. Text can only get as sharp as its 720p source without (c).
  Original plan: HUD / 2D draws: sharper filtering for UI textures at high render
  scales (the HUD is 720p art drawn into the scaled backbuffer).
  Files: `rsx_draw_engine.c`, `rsx_metal_backend.m`. Depends on 3.1.
  Quality, M/M. Verify: HUD crops at 4K before/after.
- [ ] 2.8 Draw distance / LOD override. B2 implements the GroundRush
  option with two hash-checked loader hooks in `tools/patch_detail_distance.py`.
  B2 benchmarks and race flow are verified. Check broader stone and small-prop
  LOD on a denser track (M14) before closing this item.

## Phase 3: MetalFX

Facts: no 3D/HUD split in the API (render scale applies to every target incl.
the backbuffer); a real depth surface exists; no velocity buffer is known
(unverified); the game does not jitter its projection.

- [x] 3.1 Done (2026-12-10): the presented surface's last pass is one
  opaque composite draw sampling render targets (scene, bloom, luminance),
  then HUD draws sampling only guest textures (pass dump: race frame, pass
  213, 14 draws). `eng_fx_split` = first guest-only draw after a draw that
  sampled a render target; screens without one (menus) are not split.
  Original plan: Find the 3D/HUD split point: first 2D draw on the display surface
  after the last post-processing pass. Use the pass dump
  (`RSX_ENGINE_PASS_DUMP*`) to characterise it in menus, race, pause, replay.
  Files: `rsx_draw_engine.c`. Depends on 0.4. M/M.
  Verify: split marked correctly in all screens.
- [x] 3.2 Done differently (2026-12-10): no two-scale surface cache. Every
  surface renders at the input scale; at the split the presented surface's
  handle is pointed at the MetalFX output texture until the present
  (`eng_fx_upscale` / `eng_fx_restore`), so the HUD draws render at output
  scale through the normal per-target scale. Frames without a split get the
  whole surface upscaled at present.
  Original plan: Two-scale surfaces: scene targets at the input scale, display
  surface at output (4K) scale.
  Files: `rsx_metal_backend.m` (`res_scaled`, surface cache),
  `vendor/libs/video/rsx_host_surface.h`. Depends on 3.1. H/H.
  Verify: menus, race, pause correct; no flicker on surface reuse.
- [x] 3.3 Done (2026-12-10): View > "Upscaler (Restart Required)": Off /
  MetalFX Spatial at 75 / 67 / 50% render (`GraphicsUpscaler`, env
  `PS3_UPSCALER=spatial[:ratio]`). MetalFX is dlopen'ed (no link change);
  falls back to Off if the scaler cannot be created. 4K output, MSAA etc. on:
  67% (2560x1440) 75.8 / 71.3 FPS, 75% 72.7, 50% 70.2, native 63.9. 50% is
  slower than 67% with the GPU 98% busy at every ratio: something that does
  not scale with render size dominates (to check with a trace: shadow maps,
  90 small passes, 4K FXAA/HUD). Slightly softer fine texture detail than
  native, HUD native.
  Original plan: MetalFX Spatial (`MTLFXSpatialScaler`) at the split; HUD drawn at
  native 4K; link MetalFX.framework (macOS only).
  Files: `rsx_metal_backend.m`, `tools/macos_runtime_options.cmake` or port
  CMake. Depends on 3.2, 1.2. 4K max +30-50% (est.), softer than native, M/M.
  Verify: bench 4k at input 1440p; crop comparisons vs native 4K.
- [ ] 3.4 Decided (user, 2026-12-10): full solution, option (b), real
  per-object motion vectors; no camera-only shortcut. Research:
  MACOS-PERF-BACKLOG.md "MetalFX Temporal inputs". Plan:
  1. Draw identity across frames: key each scene draw by guest vertex
     buffer address + index buffer/range + pipeline (+ order among equal
     keys); keep last frame's object matrix (c256..c259) and camera
     (c64..c68) per key. Measure the match rate on a race (target: every
     moving car/wheel/rider/debris draw matched; log misses).
  2. Motion output: in the translated scene vertex shaders compute the
     previous clip position (previous camera x previous object matrix, same
     skinning/vertex path), pass both to the fragment stage and write
     screen-space motion into an extra MRT (RG16F), transposed like the
     scene. Unmatched draws: camera-only motion + a reactive-mask bit.
     Particles/alpha: reactive mask.
  3. Jitter: Halton(2,3) sub-pixel offset via `vp_posoffset` (c513) on the
     camera draws; un-jitter for the HUD split; negative mip bias by the
     upscale ratio.
  4. `MTLFXTemporalScaler` at the existing HUD split (3.1 path): colour,
     depth (transposed to display space), motion, reactive mask, reset on
     camera cuts/menus/replays; menu Upscaler gains "Temporal[:ratio]",
     Spatial stays as fallback (resolver/caps, older macOS).
  Original notes: Findings: camera = `clip = M(c64..c67) x (world -
  c68)` in the scene vertex shaders, shared by ~820 scene draws per frame
  (recoverable per frame); jitter can go into `vp_posoffset` (c513) of the
  draws carrying that camera, no shader change; the scene is rendered
  transposed (portrait 720x1280) and rotated back by the composite
  (`tc0.zx`), so depth/motion must be transposed into display space;
  objects get their own matrix (c256..c259) and nothing ties a draw to its
  previous frame, so camera-only motion would ghost every moving object,
  including the player's car in the middle of the screen.
  Original plan: MetalFX Temporal (`MTLFXTemporalScaler`): camera motion vectors
  from depth + current/previous view-projection (identify the matrices in the
  vertex constants), sub-pixel projection jitter, reset on camera cuts;
  negative mip bias. Dynamic objects (cars, mud, particles) will ghost unless
  per-object motion is found.
  Files: `vendor/libs/video/rsx_vp_decompiler.c`, `rsx_draw_engine.c`,
  `rsx_metal_backend.m`. Depends on 3.3. H/H.
  Verify: still / fast-turn / crash ghosting crops; bench 4k.
- [ ] 3.5 MetalFX frame interpolation (`MTLFXFrameInterpolator`, macOS 26+):
  runtime-gated, with the HUD as the UI texture (needs 3.1), optional
  stacking with an upscaler. Off by default until Phase 5 decides.
  Files: `rsx_metal_backend.m`. Depends on 3.3, 1.2, 0.5. H/M.
  Verify: gate disabled on macOS 15; latency and artifact review on 26.

## Phase 4: CPU toward 120 FPS

Where the CPU frame goes (720p Unlimited, ~78 FPS = ~12.8 ms, main thread
is the limit; profile of 2026-12-09, before 4.4/4.5): ~23% waiting (SPU
job waits ~1.9 ms/frame of real job work on 2-3 workers; Havok
`sys_cond_wait`, Havok threads spinning in `cellSyncMutexLock`); the rest is
game code spread flat (top functions 1.6-2.4%) plus recompiler overhead
(4.7, 4.8). Open items may give ~10-20%; 120 FPS needs ~+50%, so the SPU
jobs (4.9) and Havok waits (4.10) must shrink too. Order: 4.0, 4.9, 4.8,
4.2, 4.7, 4.10, 4.6.

- [ ] 4.0 Fresh baseline: `bench.sh cpu` and a `sample` profile of the main
  thread, SPU workers and Havok threads on the current PGO build; update
  the shares above (vm accessors fix `6fe73e8` was never measured alone).
  L/L. Verify: numbers in MACOS-PERF-BACKLOG.md.
- [ ] 4.9 Profile the SPU job modules on the main thread's critical path
  (`MOTORSTORM_JOB_CHAIN=1` in `port/job_wait.cpp`, or `sample` of the SPU
  workers; earlier hot module `jobmod_be896a6374ba_e12230`), then speed up
  the top ones (SPU lifter output, native rewrite). Depends on 4.0. H/H.
  Verify: job-wait ms/frame down; race correctness; bench cpu.
- [ ] 4.10 Havok waits: why the main thread waits in `sys_cond_wait`
  (lr 0x00A8B330) and the Havok PPU threads spin in `cellSyncMutexLock`
  (~12% busy). Check placement (4.2) and the mutex/cond path in
  `vendor/libs/sync`. Depends on 4.0. M/M.
  Verify: wait time per frame down; physics drift check; bench cpu.

- [x] 4.1 (first pass, see MACOS-PERF-BACKLOG.md "Wait chain"): job waits are
  SPU work, not wake-up latency. Remaining: Havok-wait hop, core types.
  Trace the wait chain: per hop, start latency vs work (main to
  Havok PPU to SPURS SPU jobs and back), and which core type each thread ran
  on. Files: `vendor/include/ps3emu/ps3_ftrace.h` (spans),
  `port/job_wait.cpp`, `vendor/runtime/spu/spurs_policy.c`. Depends on 0.4.
  L/L. Verify: written breakdown in MACOS-PERF-BACKLOG.md.
- [ ] 4.2 Thread QoS / P-core placement for SPU workers and Havok threads
  (more than 10 runnable threads on 8 P-cores).
  Files: `vendor/libs/spurs/cellSpurs.c` (QoS), `tools/play-1080p60.command`
  (`PS3_WORKER_QOS_CRITICAL`). Depends on 4.1. 0-10% (est.), L/L.
  Verify: trace shows no E-core stretches; bench cpu.
- [ ] 4.3 (re-scoped by 4.1: first speed up the SPU jobs on the critical path,
  per-module profile of the SPU workers; help-while-waiting only if jobs
  are found waiting for a free worker) Help-while-waiting: the main thread runs the queued WWS job itself
  in the job wait (`func_00CF7358`) instead of spinning; same for the Havok
  waits. Check wake-up primitives first (spin beat park in the 2026-12-09 A/B).
  Files: `port/job_wait.cpp`, `tools/patch_job_wait.py`,
  `vendor/runtime/spu/spu_workload.c`, `vendor/libs/spurs/cellSpurs.c`.
  Depends on 4.1. +15-30% if half the waits go (est.), H/M.
  Verify: bench cpu; hitch trace; race-time / physics drift check.
- [x] 4.4 Done (`adb2d1b`; alone within noise). Native copy for `func_00D18624` (the game's AltiVec memcpy:
  r3 = dst, r4 = src, r5 = size; `lvx`/`lvsl`/`vperm` loop), like the existing
  native memmove override at guest 0x0036FA74.
  Files: `vendor/runtime/ppu/ppu_loader.cpp` or a `port/` override.
  Depends on 0.1. ~+2% main thread (est.), L/L.
  Verify: unit test vs the lifted version on random offsets/sizes/overlap;
  bench cpu.
- [x] 4.5 Done (`05b4d10`; with PGO retrain +4% CPU-bound). PPU lifter: emit `vperm` / `lvsl` / `lvsr` as NEON `tbl` (today a
  scalar 16-byte loop; `port/ppu_vmx_neon.h` only covers multiply-add).
  Files: `vendor/tools/ppu_lifter.py`, then re-lift `port/recompiled`.
  Depends on 0.1. +3-8% main thread (est.), M/L.
  Verify: exhaustive byte-select unit test; race correctness; bench cpu.
- [ ] 4.6 `func_00079CBC` (622 lines, VMX + FP vector math, 1.7%) and
  `func_00A2ECAC` (1077 lines, VMX math, 1.6%): identify what they compute
  from their callers (`graphify path`, call graph), re-profile after 4.5, then
  decide on a native NEON rewrite (like `port/native_geometry.h`).
  Depends on 4.5. ~+1.5% each (est.), H/H.
  Verify: native vs lifted differential test, race correctness, bench cpu.
- [ ] 4.7 Per-call-site inline cache for `ps3_indirect_call` in lifter output;
  remove the thread-local `t_ic` cache (`_tlv_get_addr` ~2%).
  Files: `vendor/tools/ppu_lifter.py`, `vendor/runtime/ppu/ppu_loader.cpp`
  (~2410). Depends on 0.1. +2-3% (est.), M/M.
  Verify: `_tlv_get_addr` gone from the main-thread profile; bench cpu.
- [ ] 4.8 Lifter: drop dead `ctx->cr` / `ctx->gpr` stores (compare results
  nobody reads, registers overwritten before use).
  Files: `vendor/tools/ppu_lifter.py`, `tools/specialize_ppu_locals.py`.
  Depends on 4.5. +3-6% (est.), H/M.
  Verify: lifter unit tests, race correctness, bench cpu.

## Phase 4b: real-time menus at Unlimited (user priority: above Phase 5)

- [ ] 4b.1 Menus and vehicle selection at unlimited FPS with real-time speed.
  Today they advance a fixed amount per frame, so `0f9a7a1` paces them to
  60 FPS outside races (`paced_frame_vblanks`, `port/main.cpp`). Find each
  per-frame menu counter / animation step in the PPU code (menu state
  machine, vehicle-select turntable, transitions, attract/intro timers) and
  route it through a real-time hook like `motorstorm_frame_ticks`
  (`tools/patch_frame_step.py` pattern: hash-guarded, out-of-tree). Then
  drop the menu pacing (keep `MOTORSTORM_MENU_PACE=1` as a fallback).
  Files: `tools/patch_frame_step.py` (or a new patch tool), `port/main.cpp`,
  `port/CMakeLists.txt`. Depends on 0.4. Effort H (per-counter reverse
  engineering), risk M (a missed counter runs fast).
  Verify: stopwatch menu transitions and turntable rotation at 60 vs
  Unlimited (frame dumps with timestamps); user play-test of all menus.

## Phase 5: true HDR and frame generation (discuss with the user next)

- [ ] 5.1 True HDR: EDR drawable (`wantsExtendedDynamicRange`,
  `MTLPixelFormatRGBA16Float`, extended linear sRGB / PQ), and patching or
  replacing the game's tonemap so the scene keeps highlight range. Decide
  after reading the post-processing chain (from 2.1 / 3.1).
- [ ] 5.2 Frame generation: MetalFX frame interpolation (3.5) on macOS 26 vs
  none. Trade-offs to present: added latency (about one frame), artifacts on
  HUD and fast motion, frame pacing with the 60/120 caps, and that game logic
  stays at the real rate.
- [ ] 5.3 Input-aware frame generation (user question): interpolation cannot
  use controller input (it needs the next real frame). Evaluate a late
  reprojection / frame warp to the newest camera (depth + camera matrices
  from 3.4, disocclusion fill), alone or on top of interpolation. Limit: the
  camera follows vehicle physics, so the newest camera is at most one physics
  step newer unless simulation is decoupled from rendering.
- Phase 5 is brainstormed only after Phases 0-4 are done (user, 2026-12-09).

## Execution order

Track A (stable 4K 60+ first): 0.2, 0.3, 0.4, 0.5, 1.1, 1.2, 1.3, 2.1, 2.2,
2.4, 2.9, 2.10, 2.6, 3.1, 3.2, 3.3, 2.3, 2.5, 2.7, 1.4, 1.5, 3.4, 3.5, 2.8; CPU items
4.4 and 4.5 in parallel.

Track B (120 FPS first): 0.2, 0.3, 0.4, 4.4, 4.5, 4.1, 4.2, 4.3, 4.7, 4.8,
4.6, then Track A from 0.5.

Both tracks: 4b.1 (real-time menus) before Phase 5.

Recommended: Phase 0, then 4.4 and 4.5 (cheap, raise every resolution's
ceiling), then Track A, then the rest of Track B. Phase 5 after the user
discussion.

## Settings compatibility matrix (for 1.3)

| Setting | Conflicts / requires | Rule |
|---|---|---|
| Render scale | MetalFX on | becomes the MetalFX input scale; output = window / 4K |
| Native 2x MSAA | MetalFX Temporal | disabled with a warning (Temporal needs 1 sample/pixel) |
| Native 2x MSAA | MetalFX Spatial | allowed |
| FXAA / SMAA | each other | mutually exclusive |
| FXAA / SMAA | MetalFX Temporal | disabled (Temporal does AA) |
| FXAA / SMAA | MetalFX Spatial | allowed, applied before upscaling |
| Sharpen | MetalFX | allowed, applied after upscaling |
| Anisotropic filtering | none | always allowed |
| Mip / LOD bias | upscaler on | automatic log2(input/output), e.g. -0.58 for 1440p to 4K; manual value overrides |
| Shadow scale | none | restart required |
| 10-bit output | drawable support | fall back to 8-bit with a log line |
| MetalFX Spatial / Temporal | each other | mutually exclusive |
| MetalFX Spatial / Temporal | `supportsDevice` | fall back to Off with a log line |
| MetalFX Temporal | camera motion vectors + jitter (3.4) | hidden until 3.4 lands |
| Frame interpolation | macOS 26, device support, 3.1 HUD split | hidden on macOS 15; off by default |
| Frame interpolation | FPS cap 30 | disabled |
| FPS cap Unlimited | none | menus paced to 60 (`0f9a7a1`) |
| Detail Distance (GroundRush) | none | restart required |
