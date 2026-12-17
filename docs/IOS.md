# iOS: preserved future platform option

> **Removed from macOS `main`.** The iOS app sources (`MotorStorm/MotorStorm iOS/`),
> the `MotorStorm iOS` Xcode target and scheme, `port/ios/`, the iOS tests and
> the iOS tooling (`tools/build_xcode_runtime.py`, `tools/*ios*`,
> `tools/test_offline_diagnostics.sh`) were removed to keep this repository
> focused on macOS. They remain in git history (last present at commit
> `9d552be`, plus the `ios-*` recovery tags in [`BACKUP.md`](../BACKUP.md)) and
> upstream in [`nossramo/motorstorm-ps3`](https://github.com/nossramo/motorstorm-ps3).
> This page and the `#if !TARGET_OS_IPHONE` guards in `port/` preserve iOS as a
> future option; paths below refer to that history.

A native iOS build of the same MotorStorm Complete Edition port (BCES00006
v03.10) is a documented future option. Active development is macOS on protected
`main` (see [`README.md`](../README.md)). This page keeps every practical iOS,
Xcode project, build, touch-control and Duo-layout note so the iOS app can be
resumed later without rediscovery.

The repository does not contain the game, firmware, saves or generated game
code. Supply your own copy (see [`README.md`](../README.md#game-you-need)).

## Platform boundary

- macOS and iOS do not share an engine build, generated sources, build caches
  or target-specific launch/Xcode settings.
- The Xcode project `MotorStorm/MotorStorm.xcodeproj` now has only the
  **MotorStorm** (macOS) target; the **MotorStorm iOS** target is in history.
- The Xcode macOS target builds an independent snapshot of the revision pinned
  in `port/macos-baseline.json` via `tools/build_macos_runtime.py`
  (`build/macos-stable/`, local only). The iOS target builds the working tree.
  A change to one does not move the other. Treat `port/macos-baseline.json` and
  `build/macos-stable` as immutable unless explicitly promoting a baseline.
- The current macOS development binary is built with
  `tools/build_macos_1080p60.sh`, not with Xcode.
- iOS packaged defaults live in `port/ios/runtime-options.json`; iOS
  dependencies in `port/ios/dependencies.json`.
- Boundary checks: `python3 tools/build_macos_runtime.py --check` and
  `python3 tools/test_macos_isolation.py --compiled`.
- Shared C/ObjC code guards macOS-only paths with `#if !TARGET_OS_IPHONE`
  after `#include <TargetConditionals.h>`.

## Last recorded iOS status

The WWS mode-7 build was reported by the user to run well on Gummi (Duo). It is
preserved as Git tag `ios-duo-20261025`, with the same mode packaged as the iOS
default. Sustained 30 FPS has not been measured on Duo. The last confirmed
driving test on Gummi 2 (iPhone 16 Pro Max) averaged 15.29 FPS, so performance
on that phone remains unresolved. Recovery tags and local signed-app archives
are described in [`BACKUP.md`](../BACKUP.md).

## Open in Xcode

Open `MotorStorm/MotorStorm.xcodeproj`.

- **MotorStorm**, destination **My Mac**: the macOS app from the pinned
  baseline. It signs locally and does not need a paid developer account.
- **MotorStorm iOS**, a connected iPhone: the iOS app. In Signing &
  Capabilities, choose your own Apple Development Team and bundle ID. The saved
  iOS setup uses the development identity that installed the tested app;
  replace it for a different account. The repository's macOS bundle ID remains
  `com.motorstorm.port.macos`; local macOS signing overrides are independent.

The game runtime is compiled as Release even when the Xcode scheme says Debug.
Running from Xcode attaches the debugger; quit the app and open it again from
the device if you want to judge speed.

iOS dependencies, once per machine:

```sh
python3 tools/build_ios_dependencies.py --sdk iphoneos
```

Restore the source and generate the game-derived code:

```sh
python3 tools/bootstrap_runtime.py
sh tools/analyze_game.sh
```

Then build from Xcode. Requirements: Xcode, CMake 3.24 or newer, Ninja and
Python 3.

## Build options

### ThinLTO

The iOS performance experiment enables ThinLTO for generated game code and the
runtime. Its objects and linker cache are isolated under
`build/ios-game/<sdk>/thinlto/`. The first build takes longer. On the
**MotorStorm iOS** target, set the user-defined setting
`MOTORSTORM_BUILD_IOS_THINLTO` to `0` to compare with the non-LTO build; remove
it or set it to `1` to enable ThinLTO again. Diagnostics record
`build_options.thin_lto`. Device gameplay validation is required before
claiming a performance improvement (`tools/test_ios_thinlto.py`).

### SPU thread round-toward-zero arithmetic

The iOS thread-RTZ arithmetic handles SPU extended-range/overflow cases with
ARM binary64 vectors. It maps the SPU bit encoding directly (exponent 255 is
finite), performs FADD/FMUL/FMLA with the existing round-toward-zero thread
mode, then truncates/saturates back to the SPU format. Ordinary cases keep the
single-precision path. This preserves the integer reference's results,
including zero, underflow, cancellation and extended finite values; it does not
approximate the game's floating-point operations.

The original integer fallback remains available: launch the process with
`MOTORSTORM_SPU_WIDE_RTZ=0` to compare, or `1` (the default). This diagnostic
switch is read by a C constructor, so set it in the process launch environment,
not the packaged runtime-options JSON. Run `sh tools/test_spu_thread_rtz.sh`
(optionally `TEST_SANITIZE=address,undefined`) for differential arithmetic and
FPCR checks. `TEST_THREAD_RTZ=1 sh tools/test_audio_dsp.sh logs/audio-dsp-capture-13`
replays locally captured DSP calls with production RTZ arithmetic; the private
fixtures are not distributed. A faster fallback microbenchmark is not proof of
a sustained race FPS improvement.

### PPU locals

The iOS PPU-local experiment keeps guest registers in native local variables
inside four sampled functions (`00A2ECAC`, `00A3AD78`, `00D18624`, `00D4CCC4`).
It uses a pinned MIT-licensed DOD3 may-dirty analysis (provenance and license in
`tools/third_party/ps3recomp/`), writes all changed registers at transfers, and
reloads every local after calls. It does not use ABI-based dead-register
elimination or change memory/float helpers. Original bodies remain in the app:
set `MOTORSTORM_PPU_LOCALS` to `"0"` in `port/ios/runtime-options.json`, rebuild
and restart for comparison. Build with `MOTORSTORM_BUILD_IOS_PPU_LOCALS=0` to
omit the pass entirely. Session metadata records `build_options.ppu_locals` and
the runtime switch. Generated copies stay in
`build/ios-game/<sdk>/[thinlto/]ppu_locals/`. Run
`python3 tools/test_ppu_locals.py --thinlto` (or `--sanitize`) for
production-body differential tests and host copy timings. Bounded tests with
mocked callees are not full gameplay validation.

### Audio filter and audio block

The audio-filter experiment replaces the prefix of one verified DSP loop with
a native recurrence using the same exact SPU arithmetic. Its final guest
iteration reconstructs every register; unsupported inputs and diagnostic
builds use the original loop. Set `MOTORSTORM_AUDIO_FILTER` to `"0"` in
`port/ios/runtime-options.json` and rebuild to compare, or build with
`MOTORSTORM_BUILD_IOS_AUDIO_FILTER=0` to omit it. Session metadata records
`build_options.audio_filter_native`. Run
`python3 tools/test_audio_filter.py --capture logs/audio-dsp-capture-13`
(omit `--capture` when that private fixture is unavailable).

The next stage selects a complete `0x32770` filter entry with
`MOTORSTORM_AUDIO_BLOCK=1` (the packaged default). Its two recurrence regions
use a buffer/coefficient/history API in `port/spu_audio_block.h`, without a
guest register file inside the DSP kernel. All four history lanes remain exact.
Checked eight-sample windows use ARM single-precision operations; the bound
`|coefficients| <= 2^8`, `|input/history| <= 2^32` limits every intermediate
below `2^120`. Other values use native binary64 vectors, with SPU precision,
extended range, saturation and flushing after every operation. Neither path
reassociates the recurrence or changes SPU round-toward-zero.

The adapter preserves both DMA boundaries, including publication of history
between the two segments. The final eight samples of each segment still run
through the retained guest body once to reconstruct every scratch register.
Unsupported layouts, overlapping buffers and diagnostic builds retain guest
execution. This replaces one filter unit, not the whole mixer/decoder. Set
`MOTORSTORM_AUDIO_BLOCK=0` at launch for the previous filter experiment;
additionally set `MOTORSTORM_AUDIO_FILTER=0` for the original lift. Run
`python3 tools/test_audio_block.py --thinlto --capture logs/audio-dsp-capture-13`
(omit `--capture` without the fixture; `--sanitize` for ASan/UBSan).

### SPU pipeline registers and counting wait

`MOTORSTORM_SPU_PIPELINE=2` keeps named native registers across 90 fused
regions in the two measured WWS modules. Every potentially changed register is
published at exits and context callbacks; observers retain the original route.
It changes neither arithmetic nor the guest memory model. `0` selects the
retained baseline. The corresponding audio variant was slower on captured
inputs and is absent from production generation (reproducible in
`tools/test_audio_worker.sh`).

`MOTORSTORM_COUNTING_WAIT=1` enables a scheduling experiment at the measured
physics counting semaphore. The original wait, CAS, backoff and post remain;
an Apple atomic compare-and-wait follows an exhausted backoff, and a successful
zero-to-one post wakes waiters. A 250 microsecond timeout covers other writers
and changes to the counter pointer. This frees CPU while waiting; it does not
reduce SPU work.

The packaged iOS development build selects `MOTORSTORM_SPU_PIPELINE=2` and
`MOTORSTORM_COUNTING_WAIT=1`; both are recorded in session metadata. Set either
to `0` for the baseline. First user-driven runs on Gummi 2 averaged 15.8 FPS
with the new SPU path and 11.8 FPS with the old path (new wait in both). Both
runs reported critical thermal state and did not replay identical driving, so
this is not a controlled speedup or a 30 FPS validation.

Validate with `python3 tools/test_spu_pipeline.py`,
`python3 tools/test_job_merge.py --pipeline` (optionally `--sanitize`) and
`python3 tools/test_counting_wait.py`. The WWS replay checks every one of 1,293
entry points against the original dispatch, including full context, local
store, exit target, interrupts and four rounding modes.

### WWS whole-batch chain (`MOTORSTORM_WWS_CHAIN`)

Packaged default `MOTORSTORM_WWS_CHAIN=7`; launch with `0` for the previous
route (process environment overrides the packaged default).

- Bit 1 replaces image 205's object-classification phase (`88D8` through the
  retained `8BE0` epilogue): world transforms, size/LOD tests, frustum and
  occluder tests, ordered output lists and counters.
- Bit 2 replaces the occluder-index sort (`DCBC` through `F010`, 212 original
  basic blocks).
- Bit 4 extends the native sort through occluder selection, ordered lists and
  the retained `F530` epilogue (236 original blocks in total).
- `1` = classification, `2` = sort, `3` = both, `7` = all three.

These stages do not replace the job manager, DMA protocol, occluder-plane
construction, image 209 physics or the audio engine. The adapter is generated
only for iOS (`tools/specialize_wws_chain.py`, `port/wws_native_chain.c`).

The native algorithm delays oriented-box transforms until sphere tests need
them and evaluates eight corners in two ARM SIMD groups. SPU rounding, extended
finite values, estimate/interpolation rules and list order remain unchanged. A
checksum-bound caller analysis follows all five callers and rejects use of
changed volatile scratch values. Pending interrupts, custom instrumentation,
unsupported layouts and batches that may reach a DMA flush retain the previous
route before any native write. No DMA, channel or job completion is removed.

The sort uses native records with cached integer keys that preserve SPU
extended-float comparisons, including signed zero and flushed subnormals. Its
median selection, equal-key partition and insertion order match the original;
tie order matters because later occlusion work consumes a bounded prefix. The
algorithm is adapted from the
[Microsoft STL implementation](https://github.com/microsoft/STL/blob/main/stl/inc/algorithm);
its license is in `port/wws_sort.LICENSE.txt`. Unsupported indices, contexts or
a depleted introsort depth budget fall back before any write.

Occluder selection tests four spheres per NEON vector using the exact SPU
arithmetic helpers. The original pairwise plane loop at `F044..F2E8` has no
memory/channel writes and no live register result; the generator checks that
before omitting it. Tests: `python3 tools/test_wws_sort.py --capture <dir>
--output <build-dir>` (add `--whole-phase` to compare all visible memory and
live registers through the retained return) and
`python3 tools/test_wws_chain.py --capture <dir> --output <build-dir>` (add
`--sanitize`; `--production-baseline <generated jobmod .c>` compares with the
current iOS pipeline). Phone fixtures, 11,600 sorting cases, 512 geometry edge
cases and unsupported-context/layout tests pass; combined host replay is about
8.3x faster than the previous production pipeline. That is not race FPS.

Device result: classification alone measured 15.42 FPS over 117 s of driving on
Gummi 2; the later mode-7 build measured 15.29 FPS over 113 s (one-second
windows 10.95 to 17.97 FPS). Thermal state was serious in both runs, and the
routes differed, so the difference is not attributable. A parked CPU trace
places audio and image 209 among the remaining large costs.

Private replay fixtures: launch with `MOTORSTORM_WWS_CAPTURE=logs/wws-capture-02`
and copy that Documents directory from the app. Captures are bounded and
disabled during performance runs.

### Native geometry kernels

Two complete box/plane predicates in WWS image 205 (`8120`, `8380`) test eight
corners in two NEON groups, then reconstruct the final guest scratch state
once. Rounding/order, every GPR, local-store contents, return target and
dispatch-step count are preserved. A checked magnitude range excludes
underflow/extended arithmetic from the batch kernel. WWS executes this module
as resident overlay 205 while retaining policy image 900; the native guard
checks that resident code owner, not just the base image.

Set `MOTORSTORM_NATIVE_GEOMETRY` to `"0"` in `port/ios/runtime-options.json` to
select the old implementation; build with `MOTORSTORM_BUILD_IOS_NATIVE_GEOMETRY=0`
to omit it. Run `python3 tools/test_native_geometry.py --thinlto
--production-baseline` or `--sanitize`. Optional
`MOTORSTORM_GEOMETRY_CAPTURE=logs/geometry-inputs` saves at most 32 compact,
pointer-free inputs per kernel (first four, then every 1024th call); replay with
`--capture <dir>`. These private fixtures are never committed.

### Renderer experiments (iOS profile only)

- **Topology reuse** (`RSX_VERTEX_TOPOLOGY_CACHE`): caches the complete
  translation of adjacent index packets (decoded vertex references, duplicate
  remapping, final triangle index list). Every input byte and all topology
  controls must match; hash equality alone never permits reuse. Vertex
  attributes are still fetched per draw. Payloads are bounded to 32 MiB plus
  metadata and at most 256 KiB scratch input. Test:
  `sh tools/test_topology_cache.sh`.
- **Direct vertex snapshot** (`RSX_METAL_DIRECT_VERTEX_SNAPSHOT`): writes
  validated raw geometry into CPU/GPU shared Metal buffers at the original
  vertex-fetch point, removing the second snapshot-to-staging copy. A separate
  pool (eight slots, 4 MiB initially, at most 16 MiB each) survives
  texture/prepare-draw submissions; pending draws and the latest GPU completion
  fence prevent premature reuse. Exhaustion falls back to the heap snapshot
  path without an extra wait. Tests: `sh tools/test_vertex_packed.sh`,
  `sh tools/test_metal_vertex_snapshot.sh`.

Set either to `"0"` in `port/ios/runtime-options.json` and rebuild/restart for
the original path.

## Launch, display and touch controls

- Opening the app starts MotorStorm automatically on a black background until
  the game's first frame. There is no startup logo, title, setup buttons, FPS
  overlay or artificial delay. Touch controls appear when the first drawable is
  presented. File validation runs off the UI thread; saved folder bookmarks
  still work. Missing game files open an error dialog with folder selection or
  retry.
- **Duo fill**: the final image is stretched to cover landscape displays taller
  than 16:9 by changing only the game view's frame (explicit resize gravity);
  the drawable and render targets keep guest resolution. 16:9 or wider screens
  keep aspect fit. `MOTORSTORM_IOS_FILL_SCREEN=0` restores aspect fit. This
  changes image proportions, not the camera FOV.
- **Controls**: just below screen center; larger left/right buttons on the
  left with Boost above them, brake/throttle side by side on the right. Size
  adapts to the safe area (up to 104 points instead of 64). No handbrake touch
  button; the top Back button keeps its input mapping without a pause symbol.
  Static translucent gradient, thin borders, SF Symbol arrows, warm yellow
  pressed state; no backdrop blur, display timer or per-frame CPU work.
  Horizontal positions follow the screen edges with a small margin, so the Duo
  cover display's asymmetric safe-area inset does not push one group inward.

## Diagnostics

Normal iOS builds compile out the offline recorder, ZIP exporter, FPS tracking,
passive CPU/GPU/audio/wait counters, the thread-clock registry, WWS
capture/statistics, periodic Metal snapshot/cache logging and the legacy
per-access SPU local-store probes. Functional counters, synchronization, error
handling and shader caches stay. This removes known debug work; its FPS effect
still needs a device comparison. Check with `sh tools/test_ios_play_build.sh`.

Opt-in Xcode user-defined settings on the iOS target:

| Setting | Restores |
|---|---|
| `MOTORSTORM_BUILD_IOS_DIAGNOSTICS=1` | offline recording and FPS samples (`sh tools/test_offline_diagnostics.sh`) |
| `MOTORSTORM_BUILD_IOS_DETAILED_DIAGNOSTICS=1` | per-draw/SPU probes, for a specific investigation |
| `MOTORSTORM_BUILD_IOS_RENDER_DIAGNOSTICS=1` | renderer wall-time phase counters, draw/byte counts (`render_phase_diagnostics`) |
| `MOTORSTORM_BUILD_IOS_SPU_LS_DIAGNOSTICS=1` | only the SPU local-store probes (`spu_ls_diagnostics`) |

Renderer phase intervals overlap (parent and child phases): do not add them or
treat wall time as thread CPU time. Recorded samples include menus and pauses;
compare driving windows only, then re-measure with the normal build.

Device control without the debugger:
`tools/ios_device_control.py --device <UDID> --out logs/<run> launch` enables
the `PAD_FILE` controller in the app's Documents directory. Then `pad 0x4000`
confirms in menus, `pad 0x0008 --reports 40` is Start/pause,
`pad 0x0200 --reports 60 --axes 128 128 128 128` is a bounded throttle,
`screenshot` captures the phone and `collect` copies performance logs. Report
counts are consumed input reports, not seconds; short four-report presses may
be missed in slow gameplay. Screenshots and transfers perturb a run: keep them
outside timing windows. Existing diagnostics ZIPs can be imported with
`tools/collect_ios_diagnostics.py`; `tools/analyze_ios_time_profile.py` reads
Instruments time profiles.

## Engine knowledge shared with macOS

Every engine discovery documented for macOS applies to iOS too:
[`ARCHITECTURE.md`](ARCHITECTURE.md), [`RSX-PIPELINE.md`](RSX-PIPELINE.md),
[`CPU-SPU-PERFORMANCE.md`](CPU-SPU-PERFORMANCE.md) and
[`GAME-PATCHES.md`](GAME-PATCHES.md). Port macOS runtime fixes to iOS only
through the iOS working tree, never by sharing build outputs.
