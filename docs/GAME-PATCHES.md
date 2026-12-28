# Game patches and user-facing engine options

MotorStorm-specific hooks into lifted game code and the options built on them.
All hooks are inserted after lifting by hash-guarded tools (see
[`ARCHITECTURE.md`](ARCHITECTURE.md#hash-guarded-patching)); none edits the
game files. Guest addresses and offsets are for BCES00006 v03.10. Runtime paths
are relative to `vendor/ps3recomp`; the macOS settings code is in
`libs/video/rsx_metal_display_layout.h` (pure parsers, unit-testable) and
`libs/video/rsx_metal_backend.m` (menus, persistence).

## Settings precedence contract

Every option resolves the same way, once per launch or on each menu change:

1. **Environment override** if set and non-empty (`PS3_*` or `MOTORSTORM_*`;
   where two names exist the first found wins).
2. **Saved preference** from the macOS View menu, stored in the
   `NSUserDefaults` suite `com.motorstorm.ps3recomp`.
3. **Runtime default / fallback**: unknown or out-of-range values fall back to
   the default, never to an error or a crash.

The log states the source, e.g. `[RSX metal] field of view: 63° (Default)
(saved/default)` or `(environment override)`. After resolution,
`rsx_metal_settings_resolve()` applies the compatibility matrix (for example
MetalFX Temporal turns off native MSAA and FXAA; options needing macOS 26 fall
back) and logs one line per change.

| Option | Env | Default | Applies |
|---|---|---|---|
| Render resolution | `PS3RECOMP_METAL_RES_SCALE` (1-4) | Full HD, 1.5x | restart |
| Frame rate | `MOTORSTORM_VBLANK_HZ` | 60 FPS (119.88 Hz) | live |
| Native 2x MSAA | `RSX_METAL_NATIVE_MSAA` | on | restart |
| Anisotropic filtering | `PS3_ANISO` | 8x | live |
| FXAA | `PS3_AA` | off | live |
| Shadow map | `PS3_SHADOW_SCALE` (1, 2, 4) | High (2048) | restart |
| Particle Quality | `RSX_METAL_PARTICLE_MAX_SCALE` | Auto (up to 2×) | restart |
| Detail Distance | `MOTORSTORM_DETAIL_DISTANCE` | Original (1x) | restart |
| Motion Blur | `PS3_MOTION_BLUR`, `MOTORSTORM_MOTION_BLUR` | 100% | live |
| Field of View | `PS3_FOV`, `MOTORSTORM_FOV` | 63° (Default) | live |
| Player name | `PS3_USERNAME`, `MOTORSTORM_USERNAME` | macOS user name | restart |

The player name (`cellSysutilGetSystemParamString` `CURRENT_USERNAME`, also
`cellUserInfoGetStat`) is resolved once in `vendor/ps3recomp` (`ps3_player_name()`):
the environment, then the saved value from
`defaults write com.motorstorm.ps3recomp UserName "<name>"`, then the macOS login
name, then `User`. Whitespace is trimmed, a name with control bytes is ignored, and
the name is cut to 63 bytes without splitting a UTF-8 character. The log shows
`[cellSysutil] user name "<name>" (environment override PS3_USERNAME|environment override MOTORSTORM_USERNAME|saved|OS user|default)`.

## Field of View

**Hook.** `tools/patch_fov.py` patches `func_0027AE30` (lifted unit
`ppu_recomp_035.cpp`, copied into the build dir by `port/CMakeLists.txt`). It
checks the SHA-256 of the whole function, then inserts one line after the
single anchor that follows the function's TOC bounds checks (`-0x2FF8` = 2.0,
`-0x2DF4` = 140.0):

```c
ctx->fpr[1] = motorstorm_adjust_fov_deg((float)ctx->fpr[1]);
```

Out-of-range sentinel inputs therefore keep the game's own branches.

**Math.** `motorstorm_adjust_fov_deg()` (`port/main.cpp`) calls
`rsx_metal_scale_vfov_deg()`. The game passes a vertical FOV that changes with
speed and boost. Instead of replacing it, the port scales it in projection
space so those changes survive:

```
k   = tan(target_hfov / 2) / tan(base_hfov / 2)
out = 2 * atan(tan(game_vfov / 2) * k),  clamped to [2, 140] degrees
```

`RSX_MOTORSTORM_BASE_HFOV_DEG` = **63.28** degrees: the probed 16:9 resting
camera (38.22 degrees vertical; a live wreck grid measured 37.85 V / 62.73 H).
Target 0 means "Default" and returns the game's value unchanged.

**Values.** Menu presets 50, 55, 60, 63 (Default), 70, 75, 80, 85, 90, 100, 110,
120 degrees. The env var also accepts any integer 50-130, optionally with
`deg` or `°`, and `default`; anything else is Default. Live: the value is read
on every camera update. `MOTORSTORM_FOV_LOG=1` logs at most once per second.
Tests: `python3 tools/test_fov.py` (hook placement, every other instruction
preserved, rejection of a modified function).

Porter note: apply FOV in the camera function, not by rescaling the projection
matrix in the vertex shader; the game's culling and LOD use the same value.

## Detail Distance

**Hook.** MotorStorm's ground-detail system (GroundRush) loads a resource whose
Near and Far ranges sit at `+0x4A8` and `+0x4AC`. Far selects cells and the
fade is derived from both after loading. `tools/patch_detail_distance.py`
inserts `motorstorm_scale_detail_distance((uint32_t)ctx->gpr[23])` right after
the resource read returns in both loaders, each SHA-256 guarded:

| Loader | Read return |
|---|---|
| `func_00736638` | `0x00736ABC` |
| `func_00737258` | `0x007376DC` |

(lifted unit `ppu_recomp_060.cpp`). The host function scales both floats and
writes them back only if both stay finite and Near < Far
(`port/main.cpp`). Scaling happens ahead of cell selection and fade, so it
needs a restart to apply.

**Values.** Original (`1`, 1x), Extended (`1.5`), Far (`2`). Measured: B2 A/B
on The Grizzly 4K max Original 62.05 vs Extended 63.33 FPS (within noise);
2026-12-17 idle 4K default 64.17 vs Far 63.78 FPS. A diagnostic check at the
Grizzly bridge found no cell or instance limit hits. Stones and small props are
not covered yet (2.8). Tests: `python3 tools/test_detail_distance.py`.

## Motion Blur 0-200%

The game's motion pass writes per-pixel velocity as a packed `half2` in an RGBA8
render target (`rt[1]`). The option scales that velocity after MetalFX and
before the blur reads it (`eng_motion_blur_apply()`, shader
`kEngMotionBlurMSL`):

- decode the two little-endian halves from the four bytes,
- keep zero and non-finite encodings unchanged,
- multiply, clamp to +-65504, re-encode;
- 100% skips the dispatch entirely; 0% clears the velocity.

The game never clears the velocity target, so pixels no draw covers keep the
previous frame's value. The original bytes are saved before scaling and put
back before the next write to the target (`eng_motion_blur_restore()`: with
native 2x MSAA the saved texture is swapped in, otherwise copied back).
Without this, those pixels compounded the scale every frame up to +-65504
(B28, #123).

Scaling vertex constant `c465` was rejected after an audit found it also feeds
`1/c465.x` and `sin`/`cos` terms. Values: 0 to 200% in 25% steps; other integers
round to the nearest step, `off` = 0, `default` = 100. Measured 4K: 0% 61.50 FPS
vs 64.17 default (not an A/B pair). Live.

## Frame-time hooks

`tools/patch_frame_step.py` routes the game's fixed 33.3 ms step
(`func_006F5808`) through `motorstorm_fixed_delta` and the race lobby counter
(`func_00412D6C`) through `motorstorm_frame_ticks`; `tools/patch_frame_step_scale.py`
scales the fixed menu steps. Details: [`ARCHITECTURE.md`](ARCHITECTURE.md#3-timing-and-vblank-model).

## Audio

- **Stereo offer** (`libs/misc/cellAvconfExt.c`): the game is offered 2-channel
  LPCM, as on a PS3 with a stereo TV. `PS3_AUDIO_CHANNELS=6|8` offers more.
  The game's 7.1 fold had hard-clipped 14.7% of race samples (B7).
- **Final-mix limiter** (`libs/audio/cellAudio.c`, macOS): CoreAudio hard-clips
  float output above 1.0 and MotorStorm's folded mix still peaks at ~2x in a
  race. Peak limiter with instant attack (no sample leaves above the 0.97
  ceiling) and ~100 ms release. `PS3_AUDIO_LIMIT=0` disables. User-verified by
  M16 on 2026-12-11.
- Open: in-game audio and music volume sliders have no effect (B20); an audio
  output setting with multichannel passthrough (1.6).

## Rendering fixes keyed to game shaders

These recognise MotorStorm programs by hash; see
[`RSX-PIPELINE.md`](RSX-PIPELINE.md): sky dither (`0x757ce8c66fa9ba6e`),
particle chain (`0xc9c93465ffd0e041`, `0xaa4067fc4ebc4612`), rut-map vertex
program (`0x239b4a38ab3d7304`), motion-blur noise tile (32x32 R8).
