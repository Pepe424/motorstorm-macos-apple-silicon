# MotorStorm on Apple Silicon (macOS)

https://github.com/user-attachments/assets/657090c3-f2b5-4dea-837c-b704787d5f4a

> **Gameplay video (full quality mirror):** [Watch MotorStorm on Apple Silicon (Google Drive)](https://drive.google.com/file/d/1OhZ87mgCp_gsj59b0NE8EmY8tGHqKR7r/view?usp=drivesdk)

The standalone Apple Silicon macOS port of **MotorStorm Complete Edition**
(PS3, `BCES00006` v03.10). The game's PowerPC (PPU) and SPU code is statically
recompiled to ARM64 and rendered with Metal. It is built on
[`nossramo/motorstorm-ps3`](https://github.com/nossramo/motorstorm-ps3), the
original MotorStorm PS3 static recompilation project, and
[`sp00nznet/ps3recomp`](https://github.com/sp00nznet/ps3recomp), the PS3 static
recompilation toolkit and runtime.

This repository contains no game files, firmware, saves or generated game
code. You need your own copy of the game.

iOS build and app files are not kept in this macOS repository;
[`docs/IOS.md`](docs/IOS.md) preserves the technical notes as a future option.

## Status (2026-12-17, MacBook Pro M1 Max, macOS 27.3)

- Playable: races, menus, wrecks and Quit Race work; game speed stays
  real-time at any frame rate.
- 60 FPS cap (default): about 59.5 FPS in races at 1440p (earlier build;
  the 720p and 4K numbers below exceed 60 at Unlimited).
- 4K render, all GPU settings, Unlimited cap (`bench.sh 4k`, idle):
  **64.17 FPS** (GPU-bound).
- 720p render, Unlimited cap (`bench.sh cpu`, warm/idle): **83.22 FPS**
  (CPU-bound: RSX render thread and main PPU thread).
- Installed build: signed LLVM PGO build (Xcode 27.3), profile trained on a
  CPU-bound 720p race.
- Goal: locked 60+ at 4K with every setting, then 120 FPS. Open work and its
  order: [`MACOS-TODO.md`](MACOS-TODO.md).

## Game you need

**MotorStorm Complete Edition**, European title ID **BCES00006**, application
version **03.10**. Place the extracted game so this path exists:

```
game/PS3_GAME/USRDIR/EBOOT.elf
```

Expected input hashes are in `research/input-manifest.json`. Never commit the
game or anything extracted from it. No license to the original game is granted.

## Build

Requirements: macOS on Apple Silicon, Xcode command-line tools, CMake 3.24+,
Ninja, Python 3, and Homebrew `sdl2` (sdl2-compat), `glslang`, `spirv-cross`,
`ffmpeg`.

```sh
python3 tools/bootstrap_runtime.py   # clone ps3recomp at research/ps3recomp-commit.txt
                                     # and apply patches/ps3recomp-local.patch
sh tools/build_macos_1080p60.sh      # first run lifts the game (port/recompiled, port/spu),
                                     # then builds into build/game
codesign --force --sign - build/game/MotorStormRecomp
```

The profile-guided (PGO) build is faster; commands are in
[`MACOS-SUMMARY.md`](MACOS-SUMMARY.md#build-and-run) and
[`docs/CPU-SPU-PERFORMANCE.md`](docs/CPU-SPU-PERFORMANCE.md#llvm-pgo).

## Play

```sh
./tools/play-1080p60.command
```

Ctrl+C in the terminal quits. Output goes to `logs/play-<date>_<time>.log`;
`logs/play.log` links to the newest. Controllers work through SDL; the
keyboard also works.

## Settings

Options are in the macOS menu bar (View) and are remembered between runs.
An environment variable overrides the saved value for one launch; invalid
values fall back to the default (details:
[`docs/GAME-PATCHES.md`](docs/GAME-PATCHES.md#settings-precedence-contract)).

| Setting | Variable | Values (default in bold) |
|---|---|---|
| Render resolution (restart) | `PS3RECOMP_METAL_RES_SCALE` | 1 (720p), **1.5 (1080p)**, 2 (1440p), 3 (4K) |
| Frame rate | `MOTORSTORM_VBLANK_HZ` (2x FPS, 30-1000) | 59.94 = 30 FPS, **119.88 = 60 FPS**, 180/240/288/480 = 90/120/144/240 FPS, 1000 = Unlimited (500 FPS); menu also has Match Display (VSync) |
| Native 2x MSAA (restart) | `RSX_METAL_NATIVE_MSAA` | **1** (the game's own 2x AA on real MSAA), 0 |
| FXAA | `PS3_AA` | **0**, 1 |
| Anisotropic filtering | `PS3_ANISO` | off, 2-16, **8** |
| Shadow quality (restart) | `PS3_SHADOW_SCALE` | 1 (1024), **2 (2048)**, 4 (4096) |
| Particle Quality (restart) | `RSX_METAL_PARTICLE_MAX_SCALE` | **Auto** (up to 2×), 1080p (up to 1.5×), 1440p (up to 2×), Native (uncapped) |
| Detail Distance (restart) | `MOTORSTORM_DETAIL_DISTANCE` | **1 (Original)**, 1.5 (Extended), 2 (Far) |
| Motion Blur (live) | `PS3_MOTION_BLUR`, `MOTORSTORM_MOTION_BLUR` | 0 (Off) to 200% in 25% steps, **100%** |
| Field of View (live) | `PS3_FOV`, `MOTORSTORM_FOV` | **0 = 63° (Default)**, presets 50°-120°, custom 50-130 |
| Sharpening (CAS) | `PS3_SHARPEN` | **0**-1 |
| VSync (every cap; always on with Match Display) | `PS3_VSYNC` | **on**, off |
| Upscaler (restart) | `PS3_UPSCALER` | **off**, `spatial[:ratio]` (MetalFX Spatial) |
| 10-bit output (restart) | `PS3_10BIT` | **off**, on |
| Window size | `PS3RECOMP_METAL_WINDOW` | e.g. `1280x720` |

With VSync off and a cap of 120 FPS or higher, visible windowed mode on a
120 Hz display spaces Metal presents at least one refresh interval apart.
Drawable availability can also limit guest FPS in this mode.

Menus run in real time at any frame rate (`MOTORSTORM_MENU_REALTIME=0` restores
60 FPS menu pacing). Planned options (MetalFX Temporal, frame interpolation,
HDR) and how they combine are in `MACOS-TODO.md`.

## Benchmarks

```sh
tools/perf/bench.sh mytest 4k   # 1280x720 window, 4K render, all GPU settings, Unlimited
tools/perf/bench.sh mytest cpu  # 720p render: CPU ceiling
```

The runner selects a race with a virtual controller, checks the race HUD by
OCR and averages the frame rate. Alternate A/B/A/B runs on an idle machine.
Method and profiling tools:
[`docs/CPU-SPU-PERFORMANCE.md`](docs/CPU-SPU-PERFORMANCE.md#5-benchmark-methodology).

## Technical & Community Documentation

Everything we learned about MotorStorm's engine, written so porters targeting
other platforms and APIs (Windows, Linux, Vulkan, D3D12, Metal, iOS) can reuse
it directly. Every constant, hash and path is checked against source.

| Document | What |
|---|---|
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | lift pipeline (PPU/SPU, hash-guarded hooks, SPU overlays), guest memory, vblank/timing model and real-time invariants, threads and critical path, macOS/iOS boundary |
| [`docs/RSX-PIPELINE.md`](docs/RSX-PIPELINE.md) | race-frame passes, render-target formats, rut-map feedback, readback stalls, surface eviction, particle chain, draw-engine state, MSAA/TBDR, sky dither, motion blur, shader pre-warm |
| [`docs/CPU-SPU-PERFORMANCE.md`](docs/CPU-SPU-PERFORMANCE.md) | render-thread findings (4.11, 4.12), lockline coherency, SPURS handoff, spin vs park, NEON/native-copy codegen, PGO, benchmark method |
| [`docs/GAME-PATCHES.md`](docs/GAME-PATCHES.md) | FOV, Detail Distance, Motion Blur, frame-time and audio hooks; settings precedence |
| [`docs/IOS.md`](docs/IOS.md) | iOS future option (files removed from this repo): Xcode project, build options, touch/Duo layout, experiments, diagnostics |

## Project documentation

| File | What |
|---|---|
| [`AGENTS.md`](AGENTS.md) | rules for every contributor and AI agent (`CLAUDE.md` and `GEMINI.md` link to it) |
| [`WORKFLOW.md`](WORKFLOW.md) | multi-agent workflow |
| [`MACOS-SUMMARY.md`](MACOS-SUMMARY.md) | current state, numbers, history, build and measurement commands |
| [`MACOS-TODO.md`](MACOS-TODO.md) | open GitHub issues in execution order |
| [`MACOS-PERF-BACKLOG.md`](MACOS-PERF-BACKLOG.md) | measurement log |
| [`BACKUP.md`](BACKUP.md) | what the repository keeps and how to restore it |

## Branches and contributions

`origin` is
[`Pepe424/motorstorm-macos-apple-silicon`](https://github.com/Pepe424/motorstorm-macos-apple-silicon).
`main` is the protected default branch; changes land through short-lived
`<type>/<topic>` branches and pull requests. Open work is tracked in GitHub
issues. Earlier lines of work are kept as `archive/*` tags.

## Credits and licenses

- [`nossramo/motorstorm-ps3`](https://github.com/nossramo/motorstorm-ps3): the
  original MotorStorm PS3 static recompilation project this standalone Apple
  Silicon macOS port was built on.
- [`sp00nznet/ps3recomp`](https://github.com/sp00nznet/ps3recomp): the PS3
  static recompilation toolkit and runtime (MIT, preserved in
  `port/UPSTREAM-LICENSE`).

Third-party notices ship with their code (see [`BACKUP.md`](BACKUP.md)).
