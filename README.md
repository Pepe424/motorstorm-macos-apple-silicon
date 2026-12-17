# MotorStorm on Apple Silicon (macOS)

A native macOS build of **MotorStorm Complete Edition** (PS3), statically
recompiled from PowerPC/SPU code to ARM64 and rendered with Metal. This is the
macOS-focused fork of
[nossramo/motorstorm-ps3](https://github.com/nossramo/motorstorm-ps3), on the
current [ps3recomp](https://github.com/sp00nznet/ps3recomp) runtime.

This repository contains no game files, firmware, saves or generated game
code. You need your own copy of the game.

## Status (2026-12-09, MacBook Pro M1 Max)

- Playable. Races, menus, crashes and Quit Race work; game speed stays
  real-time at any frame rate.
- 60 FPS mode: about 59.5 FPS in races at 1440p.
- 4K render with all GPU settings on, Unlimited cap: about 56 FPS (GPU-bound).
- 720p render, Unlimited cap: about 67-81 FPS (CPU-bound, main game thread).
- Goal: stable 60+ at 4K with all settings, then 120 FPS. Plan:
  [`MACOS-TODO.md`](MACOS-TODO.md).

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

A profile-guided (PGO) build is faster; the commands are in
[`MACOS-SUMMARY.md`](MACOS-SUMMARY.md#build-and-run).

## Play

```sh
./tools/play-1080p60.command
```

Ctrl+C in the terminal quits. Output goes to `logs/play-<date>_<time>.log`; `logs/play.log` links to the newest. Controllers
work through SDL; the keyboard also works.

## Settings

Graphics options are in the macOS menu bar and are remembered between runs.
Environment variables override them for one launch:

| Setting | Variable | Values |
|---|---|---|
| Render resolution | `PS3RECOMP_METAL_RES_SCALE` | 1 (720p), 1.5 (1080p), 2 (1440p, default), 3 (4K) |
| Frame-rate cap | `MOTORSTORM_VBLANK_HZ` | 119.88 = 60 FPS (default), 240 = Unlimited |
| Anti-aliasing | `RSX_METAL_NATIVE_MSAA`, `PS3_AA` | the game's own 2x MSAA; FXAA |
| Anisotropic filtering | `PS3_ANISO` | 1-16 |
| Shadow map resolution | `PS3_SHADOW_SCALE` | 1, 2, 4 (1024-4096) |
| Detail Distance (restart) | `MOTORSTORM_DETAIL_DISTANCE` | 1 (Original, default), 1.5 (Extended), 2 (Far ground detail) |
| Motion Blur (live) | `PS3_MOTION_BLUR`, `MOTORSTORM_MOTION_BLUR` | 0 (Off) to 200% in 25% steps (100% = Default) |
| Field of View (live) | `PS3_FOV`, `MOTORSTORM_FOV` | 0 (`63° (Default)`), `50°`–`120°` presets (`50`–`130` custom) |
| Sharpening | `PS3_SHARPEN` | 0-1 |
| Window size | `PS3RECOMP_METAL_WINDOW` | e.g. `1280x720` |

Menus stay at 60 FPS when the cap is lifted (`MOTORSTORM_MENU_PACE=0`
disables this). Planned options (MetalFX upscaling, more AA modes, 10-bit
output) and how they combine are in `MACOS-TODO.md`.

## Benchmarks

```sh
tools/perf/bench.sh mytest 4k   # 1280x720 window, 4K render, all GPU settings, Unlimited
tools/perf/bench.sh mytest cpu  # 720p render: CPU ceiling
```

The runner selects a race with a virtual controller, checks the race HUD by
OCR and averages the frame rate. Details and profiling tools:
`MACOS-SUMMARY.md`.

## Documentation

| File | What |
|---|---|
| [`AGENTS.md`](AGENTS.md) | rules for every contributor and AI agent (`CLAUDE.md` and `GEMINI.md` link to it) |
| [`MACOS-SUMMARY.md`](MACOS-SUMMARY.md) | current state, numbers, history, build and measurement commands |
| [`MACOS-TODO.md`](MACOS-TODO.md) | the phased plan: settings, GPU, MetalFX, CPU toward 120 FPS |
| [`MACOS-PERF-BACKLOG.md`](MACOS-PERF-BACKLOG.md) | measurement log |
| [`BACKUP.md`](BACKUP.md) | what the repository keeps and how to restore it |
| [`docs/UPSTREAM-README.md`](docs/UPSTREAM-README.md) | the original project README (Xcode app, iOS) |

## Branches

`macos/dev` is the default branch and holds all macOS work. `main` follows
the upstream project. Earlier lines of work are kept as `archive/*` tags.
