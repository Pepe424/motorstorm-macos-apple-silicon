# RSX pipeline: MotorStorm rendering for backend authors

What MotorStorm's RSX command stream does in a race, and every pitfall we hit
translating it to a modern API. The runtime's draw engine
(`libs/video/rsx_draw_engine.c`) is API-neutral and calls a backend through a
function table; the Metal backend is `libs/video/rsx_metal_backend.m`. The same
runtime also carries Vulkan (`rsx_vulkan_backend.c`) and D3D12
(`rsx_d3d12_backend.c`) backends, so every rule below applies to them.

Paths are relative to `vendor/ps3recomp` unless they start with `tools/` or
`port/`. Issue IDs (`B15`, `4.11`, ...) are GitHub issues listed in
[`MACOS-TODO.md`](../MACOS-TODO.md); numbers are from the M1 Max dev Mac.

## 1. A race frame

```
shadow map -> depth prepass -> main MRT pass -> lighting pass
  -> 320x180 soft particles (own downsampled depth) -> FP16 bloom chain
  -> composite into the display surface (one opaque draw sampling render targets)
  -> HUD draws (guest textures only)
```

- **Transposed scene.** The 3D scene is rendered in portrait: a 720x1280 guest
  target, with the game's own 2x AA stored as a double-width 1440x1280 surface.
  The composite rotates it back by sampling `tc0.zx`. Anything screen-space you
  add before the composite (jitter, upscaler inputs, dithering) must use
  portrait coordinates (`rsx_metal_temporal_clip_offset()`).
- **Camera constants** (scene vertex program): `clip = M(c64..c67) x (world - c68)`,
  object matrix `c256..c259`, `vp_posoffset` is `c513`.
- **Render scale applies to every guest target**, including the backbuffer.
  The HUD is drawn from 720p textures, so it is soft at 4K unless upscaled
  (`PS3_HUD_SHARP`).
- **Why 4K is heavy.** 4K native means scale 3, so the 2x AA scene shades
  4320x3840 (16.6 MP, twice a 4K screen). The scene splits into about 9 render
  passes per frame (MRT changes, 4 depth resolves, a cube snapshot, MSAA to
  packed transfers), each reloading and storing colour and depth. Heavy-dust
  frames needed ~25 ms GPU before the B8 fixes.
- GPU setting costs at 4K (ablation before the rescale fix): MSAA ~10%,
  16x aniso ~5%, 4096 vs 2048 shadows ~5%, FXAA ~0.

## 2. Render targets and formats

| Target | Guest size | Format | Notes |
|---|---|---|---|
| Scene colour / depth | 720x1280 (x2 AA = 1440x1280) | RGBA8 / D24S8 | portrait, scaled by render scale |
| Motion (MRT t1) | scene size | RGBA8 carrying a packed `half2` velocity | read by motion blur and MetalFX Temporal |
| Soft particles | 320x180 (1280x720 / 4) | colour + own depth | B5, B11 |
| Auto-exposure reduction | 64x64 | RGBA16F | CPU reads it every frame (B8) |
| Track deformation (rut) map | 4096x4096 (+2048x2048) | `B8` (8-bit) | self-sampling feedback (B15), CPU reads (B19) |
| Motion-blur noise tile | 32x32 | R8 | B4 |
| Per-vehicle targets | 32x32, ~18 per race | | addresses move every race (B10) |

## 3. Pitfalls and fixes

### 3.1 Rut map: B8 self-sampling feedback and R8 mirror (B15)

The 4096x4096 `B8` track map records ruts. Draws that update it **sample the
map they are writing**. Binding the target as both attachment and texture is
undefined on modern APIs, and dropping those draws loses the ruts.

The engine supports it behind `RSX_B8_SURFACE_FEEDBACK=1` (runtime default
off; `tools/play-1080p60.command` turns it on and requires `4096x4096` in
`RSX_ENGINE_ASYNC_READBACK_SIZES`):

- A sampled unit counts as own-target feedback only if the layouts match
  exactly (`eng_b8_surface_compatible()`: host RGBA8 surface, `color_format` 9,
  linear raster, no AA, 2D, not cube, same pitch). Swizzled, mipmapped,
  reinterpreted or sub-rectangle aliases are rejected, never sampled stale.
- Feedback reads a **persistent R8 mirror** updated only for the texels written
  since the last read (`eng_b8_mark_dirty()`, `eng_b8_update_mirror()`), not a
  full 4096x4096 copy per draw.
- The map's draws are recognised by their vertex program (writes clip XY
  straight from `ATTR0` and W from `c467.y`; body hash `0x239b4a38ab3d7304`,
  `eng_b8_position_vp()`), which bounds their dirty rectangles.
- CPU publication of the written area comes from the R8 mirror (1 byte per
  texel instead of 4).

Status: open. `MACOS-TODO.md` records the first opt-in path as costing 3x FPS;
the mirror, dirty rectangles and async publication are the mitigations now in
the runtime. Porter rule: never alias a render target as its own texture; keep
a dirty-tracked copy in the native single-channel format.

### 3.2 CPU readback stalls: stuck car 24 -> 84 FPS (B19)

When a car is stuck, the game reads the rut map from the CPU every frame. A
synchronous readback per request (submit, wait for the GPU, copy) dropped the
game to about 24 FPS. Fixes (runtime commits recorded 2026-12-13):

1. One flush per frame for rut-map reads instead of one per request.
2. Present never waits for the GPU: it publishes from the newest **completed**
   async copy; without one the rectangle stays pending for a later present. A
   per-present flush had cost ~9 ms/frame (`rsx_draw_engine.c`, present path).
3. Result: stuck car 24 -> 84 FPS.

Async readback eligibility (`eng_async_read_size()`): tiny targets
(<= 4096 texels) always; larger ones only when listed in
`RSX_ENGINE_ASYNC_READBACK_SIZES` (launcher: `2048x2048,4096x4096`).
`B8` rut maps (square, power of two, 1024 to 4096) are always eligible
(`eng_b8_frame_size()`). Level 3 drives on 1024 and 2048 maps. Before B25
(#109) its 1024 map was read synchronously, about 490 one-byte requests
per second, and the game ran at 43 instead of 58 FPS at 4K.
`RSX_ENGINE_ASYNC_READBACK=1` serves the per-frame auto-exposure read from the
previous frame instead of draining the GPU.

The same class of bug caused the B8 4K dust drop: the guest reads the 64x64
RGBA16F target every frame; with the GPU ~2 frames behind at 4K both async
copies were in flight, so every read did a ~17 ms `submit_and_wait`. Three
copies in flight fixed it (4K dusty start 58-59 FPS vs 51-56). Rule: size the
readback ring to the real GPU latency, and accept one frame of latency for
data the game tolerates.

### 3.3 Surface/zeta table eviction and pinned display buffers (B10, B14)

The engine keeps 256-entry surface and zeta tables (`ENG_MAX_SURFACES`,
`ENG_MAX_ZDEPTHS`). Each race leaves ~18 per-vehicle 32x32 targets at new
addresses. Without eviction the tables filled by race 4, target setup failed,
and every vehicle draw sampling them was dropped (`RSX_ENGINE_SINK_DROPS=1`
shows drops). Upstream LRU eviction (upstream commit `3caa2509`) had been lost
in a merge.

`eng_oldest_slot()` now evicts the least recently used entry, never one used
this frame or the last (`ENG_EVICT_MIN_AGE 2`) and never a registered display
buffer (`eng_is_display_surface()`, B14 #79): a later flip may present a buffer
that was not drawn for a while. Use counts include every sampled span, cube
face, mip level and CPU/transfer read (`eng_touch_range()`). Evicted contents
are not written back. Repro: `tools/perf/multi_race.py OUT 6 1.5` (six races in
one process). B14 remains open for follow-ups (Vulkan snapshot handle).

### 3.4 Soft-particle chain: 320x180 and depth reads (B5, B11)

Dust, mud and smoke draw into 320x180 targets with their own downsampled
depth. At high render scale the guest-size chain gives blocky edges against
cars and terrain. The Metal backend recognises the chain by fragment program
hash (`eng_particle_eligible()`):

| FP hash | Role |
|---|---|
| `0xc9c93465ffd0e041` | accumulation target, paired with its own depth |
| `0xaa4067fc4ebc4612` | packed target |

When the target is exactly 1/4 of the 1280x720 output and render scale differs
from 1, the Metal backend promotes the colour and depth targets. View →
Particle Quality applies on restart. Auto uses the scene render scale up to
2× (1440p) and caps higher scales, including 4K, at 2×. The 1080p and 1440p
presets cap the chain at 1.5× and 2×, respectively. All caps clamp to the scene
render scale, including when MetalFX renders below the display resolution.
Native uses the full scene render scale.

`RSX_METAL_PARTICLE_MAX_SCALE=<f>` takes precedence over the saved preset.
Numeric overrides have a minimum cap of 0.25×. An invalid, non-empty override
uses Auto. Setting `RSX_METAL_PARTICLE_FULLRES=0` disables promotion.

The promoted seed reads both packed samples of the same scene pixel and
keeps the closer depth. The promoted pack samples the accumulation grid at
the matching texel center on the single-tap path. Its conditional four-tap
path uses physical texel spacing. The particle depth stays on the GPU
(`particle_fullres` in `rsx_draw_engine.c`).

When the promoted chain is physically smaller than the scene, the composite
automatically uses packed scene depth and seeded particle depth to filter four
particle taps. It returns zero before reading depth when all four alphas are
zero. Equal guide depths inside the 0.001 device-depth cutoff use a single
level-zero bilinear colour sample. Other pixels drop taps at a difference of
0.001 or greater and renormalize premultiplied RGBA together. If the total
weight is zero, the closest-depth tap contributes only when its depth is at
or in front of the scene depth. A closest tap behind the scene contributes
zero, and a transparent closest tap stays transparent. Guest-size and
equal-size composites use the original sampling path.

### 3.5 Draw-engine state the backend must honour (B16)

The MotorStorm patch had carried `rsx_draw_engine.c` as a whole file from an
older engine, so upstream fixes were missing. Ported (2026-12-12):

- **Scissor**: intersect the guest scissor with the surface in sample
  coordinates (`eng_scissor_rect()`); a zero rectangle means "no scissor".
- **Polygon offset**: per topology enable (fill/line/point), factor and bias
  from `M_POLY_OFFSET_FACTOR`/`M_POLY_OFFSET_BIAS`, NaN treated as 0, bias in
  16- or 24-bit depth units (`set_depth_bias`). `PS3RECOMP_ENG_POLY_OFFSET=0`
  disables.
- **AA surface reuse and `WPOS`**: the viewport spans stored samples, but
  `WPOS` still counts guest pixels. Shaders that read `WPOS` on an AA target
  get a grid scale (`aa_sx`, `aa_sy`) patched in (`rsx_fp_apply_wpos_grid()`),
  and the pipeline key includes the grid.
- **Depth refill handle**, **tiled main memory** (`rsx_tiling.c`) and churn
  counters.

### 3.6 Native 2x MSAA and TBDR compression

- The game's own 2x diagonal AA is mapped to real 2-sample textures that its
  shaders read back (not memoryless). This shades once per pixel instead of
  once per packed sample, and is the default (`RSX_METAL_NATIVE_MSAA`,
  `rsx_metal_resolve_native_msaa()`; 4K ~67 vs ~55-65 FPS; user play-test
  2026-12-14: better image, higher FPS).
- Keep MSAA copies synced after a flush, resolve depth/colour by reading MSAA
  in place, and give depth-less passes memoryless depth. Together these cut
  transfers from 5.7 to 1 per frame and fragment time to 10.7 ms/frame at 4K
  (switches `RSX_METAL_MSAA_KEEP`, `RSX_METAL_MSAA_DIRECT`,
  `RSX_METAL_DEPTH_DUMMY`, `RSX_METAL_HOIST_SNAPSHOTS`).
- **Lossless compression.** On Apple TBDR GPUs, `MTLTextureUsagePixelFormatView`
  disables lossless compression of a render target: ~15% more GPU time per
  full-size pass at 4K. RSX texture crossbar swizzles are applied as a
  same-format view swizzle, which does not need that flag. Vulkan/D3D12
  equivalents: avoid mutable-format/typeless targets for full-size passes.
- **Shadow Gather** (default on for macOS, off for iOS;
  `RSX_METAL_SHADOW_GATHER=0`/`1` overrides, restart): each linear lookup in a
  single-level 2D shadow texture reads its 2x2 texels with one `Gather` instead
  of four `SampleLevel` calls (16 -> 4 in the lit main-scene shaders). Textures
  with more levels always take the four level-0 samples, and a comparing unit's
  sampler is pinned to level 0 whatever the guest's LOD range. Measurements by build:
  - **Pre-pin parity** (builds before the level-0 pin; not proven for every
    input): 0 of 688,513,872 race lookups differed. A scratch replay in one race
    at render scale 1 drew each Gather pass both ways from identical recorded
    inputs: 0 of 29,458,378,432 colour samples differed, and no depth samples.
  - **Final pinned implementation**: a race with the toggle unset and
    `MTL_DEBUG_LAYER=1` passed the HUD check at 00:56.40 with 0 Metal or shader
    errors. `test_shadow_compare_metal` reported 306,531 checks with 0 failures
    in each of unset, `0` and `1`. The pre-pin replay was not repeated.
  - **Final binary speed** (AC power, 4 pairs each): at 4K, GPU time -0.348
    ms/frame (95% CI -0.709..+0.014), lower in 4 of 4 pairs, and 87.7 -> 90.6
    FPS (+2.8, -2.4..+8.1), higher in 3 of 4; both intervals include zero.
    `cpu` mode 100.2 -> 101.4 FPS (+1.2, -13.6..+16.1), no measurable change.
  - **Earlier-build speed** (before the pin, 4 pairs each): 4K +8.0 FPS
    (+1.0..+15.0); QHD GPU time -0.324 ms/frame (-0.532..-0.116), lower in 4 of
    4 pairs, with no measurable FPS change.

### 3.7 8-bit sky banding: per-render-pixel dither (B12)

The sky is one textureless draw (fp hash `0x757ce8c66fa9ba6e`, MRT: t0 colour,
t1 packed motion) writing a procedural gradient into the RGBA8 scene, about 30
code values across the sky. Upscaling widens the bands. The fix adds
interleaved-gradient noise of +-0.5 LSB to t0 only, at render resolution:

```
_o0.rgb += (frac(52.9829189 * frac(dot(rsx_render_position, float2(0.06711056, 0.00583715)))) - 0.5) / 255.0;
```

`rsx_render_position` is the raster position before `WPOS` scaling. t1 must
not be dithered (it is a packed vector). `PS3_SKY_DITHER=0` disables. 1440p
capture: longest vertical colour run 6 -> 4 px.

### 3.8 Motion-blur grain (B4) and velocity scaling

- The composite jitters blur taps with a 32x32 R8 noise tile addressed in guest
  pixels. At render scale k each texel covers k x k pixels and shows as coarse
  grain. The tile is stored `ceil(k)` times finer, filled from the game's own
  values, so the dither stays per pixel (`RSX_METAL_FINE_NOISE=0` disables).
- The motion target stores a `half2` velocity in RGBA8 bytes. Scaling blur must
  decode the bits, scale in velocity space, clamp to +-65504 and re-encode;
  zero and non-finite encodings pass through unchanged (`kEngMotionBlurMSL`).
  See [`GAME-PATCHES.md`](GAME-PATCHES.md#motion-blur-0-200).

### 3.9 Shader pre-warm: `.mslcache` vs `.msl` (B18)

On macOS, `tools/play-1080p60.command` defaults to a cache shared across worktrees at
`$HOME/Library/Caches/MotorStormRecomp/msl-translation-cache`. Set
`PS3RECOMP_MSL_CACHE` to use a different directory or set it to an empty string
to disable the disk cache. Other launchers using `port/macos-launch.json`
default to the worktree's `logs/msl-translation-cache`.

Translated shaders are cached by exact HLSL-to-MSL key under `PS3RECOMP_MSL_CACHE`
as `<fnv1a64>-<translator id>.msl` files written by `rsx_shader_msl.cpp` (16-word header:
magic `RMSL`, format, glslang and spirv-cross versions, translator build id, key
and MSL lengths; then key and MSL). At boot, `prebuild_guest_libraries()` reads
each suffixed `.msl` through `rsx_hlsl_to_msl_cache_file()`, which returns the MSL only
when the header matches this translator and the key matches the current
`PS3RECOMP_MSL_FAST` / `PS3RECOMP_MSL_INVARIANT` switches, and compiles it on
Metal's threads. Files whose name
carries another translator id are skipped without being opened (#445). Legacy
`<fnv1a64>.msl` files, which nothing reads or writes any more, are deleted (#96),
but only regular files whose `RMSL` header matches their exact size; a link or an
unrelated file with such a name stays (#443). So does a replacement detected by the
final `fstatat` device and inode comparison just before `unlinkat` (#446); one made
between those two calls can still be deleted, because Darwin has no unlink by
descriptor. The boot line `pre-compiling N cached guest shader libraries (...)` counts
those apart from damaged, unknown-name or other-switch files. A render-thread
compile that misses the pre-warm logs `<program>: compiled on demand in N ms`
with the MSL size and its origin (fresh translation, disk or memory cache).
On macOS, pipeline builds over 8 ms log shader lookup time (including translation,
compilation and any wait for prewarm) and PSO creation time (including the native
2x MSAA variant when enabled). The translator id is a hash of
`rsx_shader_msl.{cpp,h}`, so editing either retires the whole cache once; code
that only manages the cache files belongs in `rsx_metal_backend.m` (#444).
Debug dumps (`RSX_ENGINE_SHADER_DUMP=<dir>`) use the same
`.msl` suffix in their own directory; mixed in, they count as unknown names.
B18 (#83): an older `.mslcache` reader (`rsx_msl_disk_cache.h`, now removed)
never matched the translator's `.msl` files, so every boot logged
`pre-compiling 0`. Rule for any backend: count pre-warmed pipelines at boot and
log the number, so a silent zero is caught.

Issue #567: with a texture LOD bias set (MetalFX, or the View menu), a background queue
also makes the mip-bias variant of every cached fragment program, and compiles the
variants that are cached already. The bias, at boot or from the menu, applies only
when Metal has compiled or refused each of them, and only if it is still the latest one
chosen. A refused variant is logged, and its draws keep the game's own LOD.
With no bias the variants are skipped.

MetalFX Temporal's scaler is always created in the background, from boot: its create
call compiles MetalFX's own pipelines, 12-16 s when the system's Metal cache lacks
them, and the guest gives up on a present after about 4 s. Until the scaler is there,
frames are drawn without jitter and take the spatial fallback; the first Temporal
frame starts with a reset history. Other sizes or another format start one new
background creation; one that MetalFX refuses is not retried.

`RsxSession` owns all of this (device, lock, libraries, queues, scaler). Background
work keeps the session it began with and does nothing once that is closed.
`rsx_shader_msl.cpp` runs one translation at a time (glslang's process state is not
documented as thread-safe), but memory and disk hits do not wait for it.

Not covered: a first run with an empty MSL cache still translates on demand, and
pipeline state objects are made at the first draw.

### 3.10 HD texture packs: dump -> upscale -> load (#469)

Everything stays on the Mac. Dumps and packs are game-derived data: keep them
outside the repository and never commit or share them.

```
mkdir -p ~/Developer/motorstorm-work/tex/dump
env PS3_DUMP_TEXTURES_DIR=$HOME/Developer/motorstorm-work/tex/dump tools/play-1080p60.command
sh tools/texture_pack/build.sh
build/texture_pack/TextureUpscale --verify-roundtrip \
    --dump-dir ~/Developer/motorstorm-work/tex/dump --out-dir ~/Developer/motorstorm-work/tex/pack
env PS3_HD_TEX_DIR=$HOME/Developer/motorstorm-work/tex/pack tools/play-1080p60.command
```

- A dump grows with every track you drive; run the tool again and it converts
  only new textures. `recipes.txt` in the pack records what made each file, so
  changed settings or a damaged file convert again (`--force` converts all).
- The default filter is Lanczos plus a mild unsharp on the GPU. `--model PATH`
  uses a local 2x RGB Core ML model instead, in overlapping tiles
  (`--tile-size`, `--halo`); alpha always uses the GPU filter. No model ships
  with the project.
- Mutable textures (from `manifest.jsonl`), normal maps, `--exclude KEY` and
  entries over the loader's 32 MiB limit stay native.
- The default `--mips authored` upscales level 0 and places authored level n
  unchanged at pack level n+1. A 2x texture is sampled one level lower at the
  same distance. The default retains 1.00x native median sharpness at pack
  level 1 across 259 Grizzly textures. `--mips upscale` upscales each authored
  level independently and reached 0.60x at the same pack size.
- BC7 comes from the SDK's `libate`. It weights colour by alpha and destroys RGB
  under alpha 0 (RMSE up to 80 of 255), so `bc7_alpha.c` competes for every
  block that is not opaque.
- `PS3_HD_TEX_BUDGET_MB` (default 256) caps the GPU memory of loaded packs.
- Test: `sh tools/test_texture_upscale.sh`.

## 4. Diagnostics

- `PS3RECOMP_METAL_LABELS=1` names encoders
  `pass WxH xSAMPLES rtN cFMT:<load><store> z<load><store>`; record with
  `xcrun xctrace record --template 'Metal System Trace'` and split per pass with
  `tools/perf/gpu_passes.py X.trace`.
- `RSX_ENGINE_PASS_DUMP*` dumps per-pass images and per-draw lines;
  `RSX_ENGINE_SHADER_DUMP=<dir>` dumps translated shaders.
- `PS3RECOMP_METAL_GPU_TIME=1` logs `[gpu time] busy=NN%`.
- Frame dumps stall ~280 ms at 4K; keep them out of timed windows
  (`tools/perf/wreck_capture.py --every 600`).
