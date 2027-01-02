# MotorStorm macOS: project summary for the next agent

Rules: `AGENTS.md`. Read this, then `MACOS-TODO.md` (the plan; every item there is
mandatory) and `MACOS-PERF-BACKLOG.md` (older measurement log).

## Handoff (state on 2027-01-02)

- **Installed game (`build/game/MotorStormRecomp`, `157,421,840 B`):** the previous build plus the game's distance fog and a crash fix, `main` @ `43351f8`, `vendor/ps3recomp` @ `56f16b0a`. SHA-256 `740b9b17d4487b03bf9ebda4ca01bffa611f5592cdbcaf618f15ace12e59f78e`. Same PGO profile as the `e1540` build. Strict signature verification passed.
  - **PR `#646` (closed `#634`, `#637`, `#639`, `#640`, `#643`):** shaders get the fog factor from the game's fog registers. A draw from a damaged command stream can no longer read past the end of video memory (`SIGBUS`).
  - **Cold shader cache** (ten runs): `Present()` timeouts 32 in the previous build, 28 in this one; no crash. The stall itself is unchanged (`#629`).
  - **Speed:** `720p cpu` (6 pairs) `113.97 -> 113.11 FPS`, p95 `+0.27 ms` (limit `+0.30 ms`, a narrow pass). `4k` was compared only before the crash fix: `+0.88%`. If pacing feels worse, compare with the backup.
- **MetalFX Temporal build (previous install, `157,438,384 B`; backup `~/Developer/motorstorm-work/backups/2027-01-02-pre-634-9960584-MotorStormRecomp`):** the `e1540` build plus the MetalFX Temporal stall fix, `main` @ `0e7fe17`, `vendor/ps3recomp` @ `2eec8bfb`. SHA-256 `768b0262bb4b844d50f32bf518b20cb2a79bb741666373e9277b92351a9d3a2d`. Same PGO profile as the `e1540` build. Strict signature verification passed.
  - **PR `#632` (closed `#567`, `#621`–`#628`):** the temporal scaler and the mip-bias shader variants are prepared in the background; draws do not wait for them. Two 4K Temporal runs had 0 `Present()` timeouts; the longest frame in the 20 s race window of the warm run was `36.7 ms`.
  - **No regression with MetalFX off** (6 ABBA pairs each): `cpu` `114.45 -> 114.34 FPS`, p95 `+0.16 ms`; `4k` `87.50 -> 86.18 FPS`, 95% CI `-10.1%` to `+7.6%`, so a `4k` loss of a few percent is not excluded.
  - **Open:** the shader cache is rebuilt once after this install. A shader missing from the cache is still translated on the draw thread (`#629`). Exit through Quit or window close was not tested in the game.
- **`e1540` build (earlier install, `157,419,600 B`; backup `~/Developer/motorstorm-work/backups/2027-01-01-pre-567-6fc572c-MotorStormRecomp`):** Stage 4b PR A plus the `e1540` denormal fix, `main` @ `6fc572c`, `vendor/ps3recomp` @ `624d6328`. SHA-256 `29d2c051677393eb98252f3c854d2781a4be2e4c1d4bfdf5d330755520e066ee`. Profile: `~/Developer/motorstorm-work/profiles/2026-12-31-e1540-cpu4k.profdata`. Strict signature verification passed.
  - **PR `#610` (`#51`, closed `#605`, `#606`):** the native `e1540` 4BE0/4CC4 loop runs with `FPCR.FZ`, so the ~29% of bones with tiny or `-0` inputs stay on it. Job replay: `16.02 -> 12.32 us/job`, bit-exact (projected `~0.063 ms/f`).
  - **No proven FPS gain.** `720p cpu` (8 pairs): `112.34 -> 113.43 FPS`, 95% CI `-0.334` to `+0.162 ms/f`. `4k` (8 pairs, two sessions): `87.21 -> 86.68 FPS`, paired 95% CI `-4.74%` to `+3.77%`. The first 2-pair `4k` run failed its gate; the 6-pair confirmation passed.
  - **Watch:** `4k` p95 was `0.92 ms` higher over the 8 pairs (95% CI `-0.21` to `+2.06`), not statistically established. If `4k` pacing feels worse, compare with `MOTORSTORM_SPU_4BE0_FZ=0` or the backup.
- **Stage 4b PR A (earlier install, PR `#581`, `431b49b`):** backup `~/Developer/motorstorm-work/backups/2027-01-01-pre-e1540-431b49b-MotorStormRecomp` (SHA-256 `6dc685721f7376bab26956d587a832a1ca5aa0f248f7cb44a7b374cfceb0904f`). `720p cpu` `111.76 -> 115.16 FPS` (`3/3` pair wins).
- **Stage 4 (earlier install, `build/game/MotorStormRecomp`, `157,500,496 B`):** PR `#556`, `main` @ `3ae3f2a`, `vendor/ps3recomp` @ `e1311708`. SHA-256 `e9e2c20994cd2305f96a9a0bac2e1547c54eb96f0157409d10a124c59883b997`. Profile: `~/Developer/motorstorm-work/profiles/2026-12-30-stage4-cpu4k.profdata`. Strict signature verification (`codesign --verify --deep --strict`) passed.
  - **Contents (`#51` stack):** WWS classify NEON (`c8639a8`), SPU NEON/memset leaves (`426d336` + `5cdc69c`), SPU per-image overlay dispatch cache plus `e1CD90`/`e12230` guarded tail-call BI fusion (`271de3c`, vendor `b0e35e6d`).
  - **`bench-stage4-cpu-abba` (`r-867f799ffc97`, `KEEP`) vs Stage 3d:**
    - `720p cpu`: `6/6` pair wins, `109.60 -> 111.86 FPS` (`+2.27 FPS` / `-0.20 ms/f`), `min_1s` `98.38 -> 104.52 FPS` (`+6.14 FPS`). `e12230` fell `25.8%` (`127.6 -> 94.7 us/job`, same-session baseline) and its tail wait drained to `0.003–0.007 ms/f`. `~0.62 ms/f` remains to `8.333 ms/f` (`120 FPS`).
    - `4k`: neutral (normal-route runs: Stage 3d `98.71`, n=1; Stage 4 `97.58`, n=2; GPU-bound).
    - `multi_race.py`: `2/2` PASS; `0` errors across all `21` `native.log` files.
    - FPS is comparable only within the session: the same Stage 3d binary measured `113.57` earlier and `109.60` in this ABBA.
  - **`verify-stage4-side-findings`:** pre-existing `TEST_SANITIZE=thread sh tools/test_spu.sh` races and thread leak, filed as `#555`.
- **Stage 3d (earlier install; `157,388,176 B`):** Ad-hoc-signed Clang PGO build from stack commit `5c9aeff`, equivalent to `main` `1240c70` with `vendor/ps3recomp` `c6f94bfe`. SHA-256 `b835d900ef02bb158efd9efec44008383572f687c8ec285c2bdddc9f544dee27`. Profile: `~/Developer/motorstorm-work/profiles/2026-12-30-stage3d-cpu4k.profdata`. Strict signature verification passed.
  - **`bench-stage3d-abba` vs Stage 3c:** Mean `720p cpu` rose from **`107.78` to `113.57 FPS`** (`+5.79 FPS`, `-0.49 ms/f`, `3/3` pair wins), peaking at `115.50 FPS`. The logged `4k` means were `95.22` vs `94.13 FPS`, with thermal ramp across both arms and a slow-route baseline run (`#517`). All 11 native logs had zero failure-signature hits.
  - **`b-ftrace`:** `e1CD90` fell `31.1%` to `0.972 ms/f` (not reproduced at Stage 4 ABBA: Stage 3d gave `20.2` / `21.9 us/job`). Havok join wait fell `0.163 ms/f` to `1.587 ms/f`, and `cellSyncMutexLock` fell `0.126 ms/f` to `0.330 ms/f`.
  - **Stage 3c backup:** `~/Developer/motorstorm-work/backups/2026-12-30-stage3c-682d60f-MotorStormRecomp` (SHA-256 `f966590220511dc4c0185bce7047c5b2146e3d14ecbec6d4762782c61b0f31b0`).
  - **Stage 3b backup:** `~/Developer/motorstorm-work/backups/2026-12-29-stage3b-10202a3-MotorStormRecomp` (SHA-256 `21654fcb5cef8a249ab8d37f3ac46d39fc852c83ba3c879a1b8bdce521104ea7`).
  - **Earlier backups:** `~/Developer/motorstorm-work/backups/2026-12-29-497b0f8-MotorStormRecomp` (`497b0f8` Stage 3, SHA-256 `0a1d9055523631c9c28da0e45784c75b8fa21bd0aacda2843e8ed52fe4dacef1`), `2026-12-29-fcc7813-MotorStormRecomp` (`a361c42e...`), `2026-12-28-e85352f-MotorStormRecomp`, `2026-12-25-1af0355-MotorStormRecomp`, `2026-12-23-4121f7e-MotorStormRecomp`, `2026-12-19-ce283e0-MotorStormRecomp`.
- **Stage 3d merges (`1240c70`):**
  - **PR `#532` (`3aafffb`):** Synced the Stage 3c summary and execution plan.
  - **PR `#545` (`3337a97`, `#51`, closed `#533`–`#535`):** Shipped `e1CD90` Option A2 with a faster wide-exponent path and native NEON bodies at `0x1CA70` and `0x1D008`.
  - **PR `#546` (`1240c70`, runtime `c6f94bfe`, `#52`, closed `#536`, `#538`, `#541`, refs `#537`, `#539`, `#540`):** Enabled `SPU_GETLLAR_WAIT` on macOS 14.4+ to park spinning SPUs on reservation validity after bounded polling.
- **Stage 3c additions installed (`682d60f`):**
  - **PR `#516` (`33c52b4`, runtime `1f141f8c`, `#96`, closed `#512`):** Shared `PS3RECOMP_MSL_CACHE` across worktrees, logged pipeline builds over `8 ms`, and recorded deleted-file hunks in `patches/ps3recomp-local.patch`.
  - **PR `#519` (`0ef2475`, `#60`, refs `#517` and `#518`):** Enabled whole-program PPU non-volatile reload elimination by default. It dropped `327,273` reloads and cut `__text` by `5.01%` to `149,264,020 B` in the PR build. `720p cpu` gained `2.62 FPS` (`108.43` to `111.05 FPS`). Full 4K verification with `PPU_CSCHECK=1` was clean. Slow-route variance is tracked in `#517`.
  - **Closed `#503`:** The reported zero-compile `~180–192 ms` spikes occurred only on user-triggered Race Restart frames. In the traced restart, main PPU CPU time during the Havok reset accounted for `99.1%` of wall time. The investigation found zero mid-race or RSX stalls of this kind.
  - **PRs `#526` (`0039aae`), `#527` (`e818564`), and `#530` (`682d60f`):** Shipped hybrid texture upscaling (closed `#469` and `#521`–`#524`, refs `#520`, `#525`, `#528`, and `#529`). Includes opt-in Apple7 `PS3_TEX_MIP_BIAS` via SampleBias and QHD HUD sharpening, the immutable `RSXHDT01` dumper and asynchronous `RSXBC701` BC7 loader with a `256 MiB` default budget, and `tools/texture_pack/TextureUpscale.swift` with Metal Lanczos-3 `--mode sharp`, Core ML `.all`, the `bc7_alpha.c` fix, and `--mips authored` by default.
- **Stage 3b additions installed (`10202a3`, on top of PR `#492` + PR `#487`):**
  - **PR `#496` (`#369`, `94657e7`):** Guarded PPU vertex-constant FIFO packing default ON on macOS (`MOTORSTORM_FIFO_PACK=0` disables); `bench-fifo-pack-369` `720p cpu` `+2.21 FPS` (`+2.11%`, `106.99` vs `104.78`), `p95_ms -0.36 ms` (`3/3` wins).
  - **PR `#502` (`#52`, `10202a3`, runtime `46809405`):** Zero-`dmb` lock-free 4-slot `os_sync_wait_on_address` wake table (`SPU_HOST_WAIT_ULOCK=0` disables) + bounded lock-free `GETLLAR` recheck (`SPU_GETLLAR_FAST=0` disables); `bench-havok-sync-ulock-52` won `5/5` pairs (`720p cpu` `+2.06 FPS` `106.33 -> 108.39`, `min_1s` median `+4.98 FPS` `97.94 -> 102.92`; `4k` `2/2` `99.23–100.22 FPS`).
  - **Dropped (`#51` `e1CD90` `job_merge --allow-calls`):** `90df04ac` parked unmerged (`-3.53 FPS` `-3.28%` on `720p cpu`, `1/3` wins).
- **Stage 3 CPU stack (PR `#492`, `main` `497b0f8`, runtime `978c0cf5`):**
  - Ships `ppu-ctx-trampoline-60` (`#60`), `spu-bi-fusion-51` (`#51`, `49/64` BI sites), and `e1540-4be0-neon-51` (`#51`, inlined `ms_e1540_4cc4_native`); old `havok-sync-wake-52` (`47a994b`) replaced cleanly by PR `#502`.
  - **`bench-stage3-ship` vs `a361c42e` (`fcc7813`):** `720p cpu` (3 pairs) `106.07` vs `104.13 FPS` (`+1.94 FPS` / `+1.86%` mean; median `107.82` vs `104.67`, `+3.15 FPS` / `+3.01%`, `2/3` pair wins); combined 6 pairs (`bench-stage3-clean-abba` + `bench-stage3-ship`) `107.16` vs `104.63 FPS` (`+2.53 FPS` / `+2.42%`, `5/6` won). `4k` `Auto` particles Pair 1 `98.72` vs `97.94 FPS` (`+0.78 FPS`); Pair 2 (`89.17` vs `95.94 FPS`) hit a 3-sec in-race `cbs=248/270/235` event at secs `155–157` mid-window (matched baseline `87.61 FPS` at `cbs=258/282/235`). `multi_race.py` `2/2` PASS (`rc=0`, `0` `newer-alias` / `rejected colour feedback` hits).
- **`#110` (`B26` B8 alias fix, PR `#487`, `main` `744bcec`, runtime `0ffb223f`):** Included in `10202a3`; `seed_serial` tracks `eng_surface_get` reads so stale dead B8 surfaces no longer lock new `MAIN` rut maps at `serial=0` (live multi-race verification ready for play-test).
- **2026-12-25 state (now superseded in `build/game` by Stage 4):**
  - Earlier `c0f5c08` (`ef8fb719`) commits below are all included in `10202a3`. FPS pairs here are A/B within one session; do not compare them across entries.
  - `#226` (`#138`/`#199`/`#210`): `bench.sh`/`run_race.py` fail on driver failure, early exit or a short sample window; guest frame times also when minimized; the running-game guard sees `MotorStormRecomp-<variant>`; `multi_race.py --help` prints usage and exits instead of starting a run.
  - `#227` (`#144`, `#222`–`#225`): fail-closed launcher; native WWS overlays register only when `MOTORSTORM_NATIVE_JOBS` is exactly `1`; `build_macos_1080p60.sh` honours `PS3RECOMP_DIR` (`EXTRA_CMAKE_ARGS` still wins); more tests wired into `tools/test_runtime.sh`.
  - `#243` (`#209`, `#228`, part of `#215`): `PixelFormatView` only on MSAA depth twins with stencil writes, and no longer on the promoted 1x particle zeta (a 2x pass on it falls back to 1x; that never fired in the bench). `bench.sh 4k` tested both changes together, old = `RSX_METAL_DEPTH_PFV=1 RSX_METAL_PARTICLE_DEPTH_PFV=1`, new = defaults: +4.88/−0.50/+2.28 FPS in 3 undisturbed pairs, mean +2.22, inside the noise.
  - `#250` (`#221`): the build stops when `port/spu` is stale against its 12 fingerprinted lift inputs.
  - `#259` (`#181`): HUD upscaler skips the boost gauge's ramp and mask. Lost gauge pixels 2,470 of 33,859 (7.3%) -> 0 over 31 probed 4K frames; no measurable FPS change. The soft 256x128 source stays open in `#71`.
  - `#261` (`#219`): snapshot texture pool. Release PGO, 3 matched pairs, race script without the final `100:0x4000` press: **`4k` 57.78 -> 75.67 FPS (+31.0%, 1 s low 51.69 -> 64.36, 3/3 won)**, `cpu` 93.82 -> 95.01 (+1.3%, 3/3 won); pool peak 586.28 MiB.
  - `#265` (`#105`): 30/60/90/120/144/240, Match Display and Unlimited (500 FPS) presets, independent VSync. Race clock ratio 1.0000–1.0002 at 119.88/240/288/1000 Hz vblank (visible 720p window, VSync off, idle bike). No measurable regression at 240 Hz, VSync off, minimized (baseline/new runs: `cpu` 2/3, `4k` 2/2). Races stayed below 120 FPS, and the View menu was not clicked, so Match Display and live switching need a user check.
- **Tried and not merged (issues still open).** "Short script" = race script without the final `100:0x4000` press, in both arms; do not compare it with default-script numbers.
  - `#174` fragment-program fast lookup, dropped: short script, 6 pairs each, `cpu` 90.87 -> 89.30, `4k` 71.14 -> 70.31; both 95% intervals include 0. These means include pairs disturbed by other processes; without them (3 pairs each) the sign flips to +0.96 and +0.65 FPS, so this is noise.
  - `#77` Rank 1 encoder-state reuse, dropped, no measurable gain: `4k` +2.37 FPS in 3 default-script pairs (off first), −0.81 in 3 short-script pairs (on first), +0.78 over all 6; `cpu` 91.46 -> 91.25 (3 short-script pairs).
  - `#192` `MOTORSTORM_JOB_ARITHMETIC=ON`, dropped, stays OFF: `cpu`, short script, on top of `#191`, 4 rounds: 93.46 OFF -> 88.93 ON with `MOTORSTORM_JOB_SCOPES=0xf1` (−4.9%, 0/4 won), 87.34 ON with scopes unset; it loses the e12E10 A87C fast skip (`#239`).
  - `#191` constant-target SPU branches, held: `cpu`, short script, 92.23 -> 93.25 (+1.1%, 7/11 pairs won, p = 0.24). The PGO profile lacks 229 changed functions; retrain, then repeat.
- **In progress:** `#103` (L2 gamma).
### Earlier history (2026-12-23 and prior)

- **2026-12-23 Wave C + Stage 6 PGO (`main` `4121f7e`, runtime `30c70561`):**
  - Landed PRs: `#150`/`#151`/`#153`/`#154` (B24 physics/pad/save fixes), `#164`/`#167` (`#161` PPU register locals), `#169`/`#175`/`#179` (`#129`/`#134` NID `0xA9A76FB8` resolved/`#152` flake), `#185` (`#48` Temporal no HUD split), `#194` (`#182`/`#188` macOS env defaults), `#195` (`#186` job-chain spin path), `#196` (`#119`/`#176`/`#177`/`#183`/`#184` harness & test fixes), `#212` (`#111` configurable player name defaulting to macOS username), `#213` (`#180` Metal `PixelFormatView` validation fix + `#36` Outcome B twin-tap MSAA composite), `#214` (`#198` PPU `spu_host_line_committed` wire + `#197` SPURS inline admission on by default).
  - Historical Dec 23 PGO binary (`4121f7e`, runtime `30c70561`, SHA-256 `42fe6ba6dcc19480a0c6c946da040bf6aa8ee7d8df653b754fc56ba20c954b2a`) is backed up at `~/Developer/motorstorm-work/backups/2026-12-23-4121f7e-MotorStormRecomp`.
  - Validation (`#141` closed, `#215` attributed): all 6 runtime/patch test suites PASS (`apply --reverse --check` exit 0); 2-race `multi_race.py` PASS; `0` failure signatures across 11 `native.log` files (`UNRESOLVED NID 0xA9A76FB8` gone).
  - A/B/A/B vs Dec 19 PGO (`ce283e0`): **`cpu` 93.50 vs 83.63 FPS (+9.87 FPS, +11.8%, won 3/3)**; **`4k` matched at 1080p particles (`RSX_METAL_PARTICLE_MAX_SCALE=1.5`) 65.64 vs 63.14 FPS (+2.50 FPS, +4.0%, 1 s lows 62.00–64.02 vs 56.97–60.00, won 2/2)**; **`4k` default native 4K particles (`#139`) 58.75 FPS** (−6.89 FPS / −10.5% vs capped `1.5`, lows 47.01–53.00; tracked in `#215`).
  - `#171` (`0x1E9C` VP upload dirty-on-change, 86.4% identical words) held in preserved worktree `cpu-rsx-171` pending `#217`: `bench.sh` parks the bike at an uncontrolled heading, the likely cause of the `#211` rejects (`WRONG WAY!` 6/7 vs 0/14).

- **2026-12-18/19 Stage 1 fixes & cleanup:** #107 standalone cleanup and docs, #120 (B24) slow-frame clamp, center 128 and `F3` scaling, #122 (B23) sRGB layer, #124 (B21) pass-dump alpha/MRT logging, #125 (B28) Motion Blur at 150% with velocity restore and MSAA twin, #127 (B25) 1024–4096 `B8` async rut maps (L3 4K rose from 38.4–39.4 to 56.0–58.8 FPS), #128 (B26/B15) mip/sampler dump and ~0.5 FPS cost for B15, and #133 (B22/#126) `<key>-<translator>.msl` shader cache isolation and sparse `cellVdec` empty-sequence logging. B20 (#98) closed and #134 filed.
- Historical Dec 19 baseline (`ce283e0`) is backed up at `~/Developer/motorstorm-work/backups/2026-12-19-ce283e0-MotorStormRecomp` (SHA-256 `194d830ab9cebd78a816537d12d6008257997f8f1241c9ef219ad778852e69a3`). See the Stage 1 play-test checklist in `MACOS-TODO.md`.
- A/B/A/B against the previous PGO binary measured **64.80 FPS** vs **65.53 FPS** at `4k` (−1.1%, ~95.7% GPU busy, within noise) and **71.50 FPS** vs **70.39 FPS** at `cpu` (+1.6%, three valid runs each, overlapping ranges, within noise). `multi_race.py` 2-race PASS at **51.9 FPS** with zero crashes or dropped draws. The only unresolved NID logged was the pre-existing `UNRESOLVED NID 0xA9A76FB8` (#134), once per run.
- Phase 2 View Options 2026-12-17: Added `2.11` (#70) `Far (2x)` Detail Distance preset, live `Motion Blur` (`0% (Off)`–`200%`, via deferred post-MetalFX packed-`half2` velocity `rt[1]` clear/scale; `c465` excluded after `1/c465.x` + `sin/cos` audit), and live `Field of View` (`50°`, `55°`, `60°`, `63° (Default)`, `70°`–`120°`, SHA-256-guarded `patch_fov.py` hook on `func_0027AE30` bounds-checked path). Warm/idle `bench.sh cpu`: **83.22 FPS** (`83.44`/`83.00`, min `75.87`/`78.13`) vs `opta` `78.78`; idle `4K` default: **64.17 FPS** (`min 61.95`); `DD=2x 4K`: **63.78 FPS**; `MB=0% 4K`: **61.50 FPS**; `multi_race.py 2` passed cleanly with all 3 active. (`50–60°` FOV and `175–200%` blur presets added afterward and rebuilt/unit-tested; not re-benchmarked).
- 4.12 (#86) Option A 2026-12-17: M0/M0b profiling showed pure FIFO parse is 9.8% active (below 10% gate) and Main PPU (11.04 ms/f) + Metal GPU (9.89 ms/f) cap 1080p headroom. Per `review-v3` and user decision (Opt A), Boundary B (`M1–M4`) and Mode 2 (`M5b–d`) are on hold; landed `M5a` single-owner draw pre-work extraction (`rsx_prework.{h,c}`, `test_rsx_prework.c`) and 4 pre-existing mode-0 fixes (`#89` nil-fence overwrite + atomic `s_eng_encoding_failed`, `#90` `s_report_data` sync, `#91` `gcm_note_spu_put` lock+wake order, `#92` `display_buffers`/`last_flip_buffer` sync). Warm A/B (`bench.sh cpu` 720p): 78.78 FPS (`78.95`/`78.60`) vs baseline 75.03 FPS (`74.89`/`75.17`); warm `4k`: 65.16 FPS (`opta-4k-r2`, `r1` had a 17.02 FPS warmup dip, avg 61.44) vs baseline 62.77/63.94 FPS; `multi_race.py 6` passed all 6 races.
- B8 (#68) 2026-12-11 (runtime 87954f2b, ef21701a, c9cbc343, 83fe6b6f; PGO build `build/b8pgo`, installed as `build/game` 2026-12-11): 4K dusty start 58-59 FPS vs 51-56 for `build/game`. Main cause: the guest reads a 64x64 RGBA16F target every frame; with the GPU ~2 frames behind at 4K both async copies were in flight, so every read did a ~17 ms submit_and_wait (now 3 copies). Also particle chain capped at 1080p-equivalent (-0.7 ms GPU) and depth resolves hoisted out of the 4K scene pass (-1.6 ms GPU, Codex patch). Benchmark note: frame dumps (`--every`) cause ~280 ms hitches at 4K; use `--every 600` and drop dump seconds.
- 2026-12-11 user play-tests of the B8 build: dust edges fixed; mud and smoke still wrong (B11 #74); track-select menu still too fast (4b.1); FPS in real play not clearly higher (windowed A/B within noise: new 58.1/49.9, old 55.9/51.3). Closed B7 (#23) and M16 (#15) after the audio play-test.
- Why 4K is heavy: the game renders its scene with its own 2x AA as a double-width 1440x1280 surface, so 4K native shades 4320x3840 (16.6 MP, 2x a 4K screen) even with the MSAA option off; heavy-dust frames need ~25 ms GPU on the M1 Max.
- At 1080p/1440p the limit is the RSX render thread (FIFO decode + draw translation + Metal encode) at 100% (`sample`: 472/477), main PPU thread ~50%; per-core graphs never show 100% because macOS migrates the thread (4.11 #77). MetalFX did not improve FPS in those runs. Scene texture LOD bias now uses translated fragment shaders on Apple7, including in Temporal mode.
- 2026-12-16 macOS 27.3 (26C62) / Xcode 27.3: clean PGO rebuild in `build/macos273-pgo` (an old build dir with macOS 15 LTO objects fails to link: 'linking with album file, but -target option was not specified'); runtime `901c1fb6` makes native 2x MSAA the default (user play-test 2026-12-14: better image, higher FPS). Bench under load (avg 148): 720p 96.2/79.2 vs 87.6/81.4 installed; 4K 61.1 vs 56.0; 2 races no dropped draws. Backup: `~/Developer/motorstorm-work/backups/pre-msaa-default-macos272-MotorStormRecomp`.
- 2026-12-12 B16 (#81): the MotorStorm runtime patch carries rsx_draw_engine.c as a whole file from an older engine, so upstream fixes were missing (eviction 3caa2509 was one). Ported by Codex Sol: scissor, polygon offset, AA surface reuse, depth refill handle, churn counters, tiled main memory, AA WPOS. Engine tests run again (`tools/test_runtime.sh`: engine, fp cached-size, surface seed; all pass). Review fixes of the ports in progress. CPU ceiling (bench cpu) 86.0 FPS; the B10 review range touch had cost ~10% (75.6) and is now gated. New issues: B15 (#80, track-map feedback draws dropped; design posted), B14 (#79), B16 (#81).
- 2026-12-12 B12 (#76): the sky is one textureless draw (fp `757ce8c66fa9ba6e`, MRT: t0 colour, t1 packed motion) writing a procedural gradient into the RGBA8 scene (same 8-bit target as PS3; upscaling widens the bands). Its t0 now gets +-0.5 LSB interleaved-gradient dither (`PS3_SKY_DITHER=0` off), runtime `f3afd9b6`. 1440p capture: longest vertical colour run in the sky 6 -> 4 px. Needs a user check in the overcast canyon section.
- 2026-12-12 B10 (#72) fixed (runtime `5cad834a`): the engine's 256-entry surface/zeta tables never evicted (upstream LRU eviction 3caa2509 was lost in the MotorStorm merge). Each race leaves ~18 per-vehicle 32x32 targets at new addresses, so by race 4 `eng_current_target_set` failed for them and every vehicle draw sampling them was dropped (`RSX_ENGINE_SINK_DROPS=1` showed it). Repro and check: `tools/perf/multi_race.py OUT 6 1.5` (race, pause, Quit, Play again). Before: race 4 had no vehicles on 4 runs and 3 vehicle types. After: player vehicle drawn in all 6 races, vehicle select clean. B9 (mud at start/select) not reproduced by the script before or after; likely the same cause in long sessions; needs a user play-test.
- B10 (#72) reproduced live 16:06 on `build/b8pgo`: Rain God Mesa, 6th race in one process, vehicle bodies not drawn from the race start (shadows and dust drawn, FPS 83); next race some vehicles drawn, some not; a missing one never appears. Predates B8 (first seen on the pre-B8 build). Hypothesis: stale renderer cache keyed by guest address (vehicles reload at 0x18B00000 every race). Evidence `~/Developer/motorstorm-work/b10/`. Next: scripted multi-race run in one process with pass dumps.
- B12 (#76) sky banding: steps 14-41 px, capture `~/Developer/motorstorm-work/b9/sky-full.png`. New TODO items today: 1.6 audio output setting (#73), 1.7 settings without restart (#75), 2.11 2x detail distance (#70, not in the menu yet).
- Benchmarking: `wreck_capture.py --every 600` and drop the 2 dump seconds (a 4K frame dump stalls ~280 ms); GPU time per frame from xctrace (`tools/perf/perframe2.py`, `tools/perf/gaps.py`) is steadier than FPS; CPU blockers via `PS3_FTRACE` + `frame_blockers.py`.
- 3.4 (#48) milestone b WIP (runtime 93c62796, built in `build/try`, not installed): Temporal runs on the resolved scene colour before the composite (composite + HUD at output res), reactive mask from opaque/final diff. Next: clean 4K benchmarks (MSAA on), gpu_passes profile, wreck/quit/second race. New 2026-12-11: B8 4K FPS in dust (B5 costs 3-6 FPS; dusty 4K ~53 even without it), B9 mud at race start, 2.11, 2.12; M17 partial fail, M18 failed.
- B5 (#21) fixed (particle chain at scene resolution), waiting for M17.
- 4b.1 (#61) menus real-time at any FPS (five frame-locked steps scaled by
  the measured frame interval); menu pacing now off by default
  (`MOTORSTORM_MENU_PACE=1` forces it, `MOTORSTORM_MENU_REALTIME=0` = old).
- Open work, in the user's order: B1 car sunk into the
  ground in the crash scene, 4b.1 real-time
  menus at Unlimited, then the rest of Track A/B. 3.4 (MetalFX Temporal) comes
  after 4b.1, as the full per-object-motion solution (user decision). Research is in `MACOS-PERF-BACKLOG.md`.
- B6 (boost feels faster): measured, game time tracks real time in boost;
  waits for the user's M15 (details: issue #22).
- B7 (audio distortion) fixed; M16 passed 2026-12-11 (#23, #15 closed).
- Check `uptime` before benchmarking (load average below 12). The B2 runs
  started at 3.95–11.97. Earlier HUD/noise/VSync changes lack isolated FPS
  measurements.
- Test runs start minimized (`bench.sh`, `PS3RECOMP_METAL_BACKGROUND=min`):
  keep it that way, the user works on the same Mac.

## Goal

MotorStorm (PS3), statically recompiled to macOS on Apple Silicon (dev Mac:
M1 Max, macOS 27.3 / Darwin 27.3.0, Xcode 27.3):

- Stable 60+ FPS at a 4K render with all GPU settings on; then 120 FPS.
- Game speed and logic must stay correct at any frame rate.
- Graphics, quality and MetalFX features are user options, with conflicts
  resolved automatically and runtime fallbacks for unsupported Macs/OSes.
- No faster hardware. Frame generation was excluded earlier; the user now
  wants to discuss frame generation and true HDR (see MACOS-TODO.md, Phase 5).

## Rules

All rules are in `AGENTS.md` (the one rules file for every agent; `CLAUDE.md`
and `GEMINI.md` link to it). Engine write-ups for porters: `docs/ARCHITECTURE.md`,
`docs/RSX-PIPELINE.md`, `docs/CPU-SPU-PERFORMANCE.md`, `docs/GAME-PATCHES.md`;
iOS (future option): `docs/IOS.md`.

## Where things are

Layout rules: `AGENTS.md`, section "Workspace layout".

| What | Where |
|---|---|
| macOS work tree | `~/Developer/motorstorm-worktrees/macos` (git worktree of the main repo) |
| Branch | `main` (protected default branch) on `origin` = github.com/Pepe424/motorstorm-macos-apple-silicon (public, standalone); changes land via `<type>/<topic>` branches and PRs |
| Runtime (ps3recomp) | `vendor/ps3recomp` in the work tree = git worktree of `~/Developer/motorstorm-ps3/vendor/ps3recomp`, local branch `main`, on top of upstream ps3recomp `e85647a3`. The repo carries it as `patches/ps3recomp-local.patch` against `research/ps3recomp-commit.txt` |
| Generated sources | `port/recompiled`, `port/spu` (gitignored; copied from the last build; `ppu_recomp.h` carries the always_inline accessors) |
| Current binaries | `build/game/MotorStormRecomp` (`157,500,496 B`), Stage 4 Clang PGO (installed path only; no Stage 4 copy in `~/Developer/motorstorm-work/backups`, latest is Stage 3c). SHA-256 and profile are in `HANDOFF.md`. |
| PGO profiles, traces, logs, benchmark output | `~/Developer/motorstorm-work/{profiles,traces,logs,bench}` |
| Archived lines of work | tags `archive/macos-1080p60`, `archive/macos-1080p60-perf`, `archive/macos-translator-opt` (Antigravity), `archive/codex-macos-window-input` (pre-upstream fire and bike-shake fixes); runtime tags `archive/*` in the vendor repo |
| Perf scripts | `tools/perf/` |

Regenerate the runtime patch after any vendor commit:

```sh
cd ~/Developer/motorstorm-worktrees/macos && V=vendor/ps3recomp && base=$(cat research/ps3recomp-commit.txt) && out=patches/ps3recomp-local.patch && \
( cd $V && git diff --binary --diff-filter=M $base HEAD -- . && git diff --binary --diff-filter=A $base HEAD -- . ) > $out.tmp && \
( cd $V && git apply --reverse --check ../../$out.tmp ) && mv $out.tmp $out
```

Check a restore the way a fresh clone does it (`tools/bootstrap_runtime.py
--check` reports "different HEAD" in this worktree by design, because the
runtime commits sit on top of the pinned commit): clone the runtime at
`research/ps3recomp-commit.txt` into a scratch dir and `git apply --check`
the patch.

## Build and run

```sh
# Release build (all generated-code passes on)
sh tools/build_macos_1080p60.sh                      # into build/game
BUILD_DIR=build/try sh tools/build_macos_1080p60.sh  # any dir
# PGO: instrumented build, train, merge, optimized build
BUILD_DIR=build/pgo-gen EXTRA_FLAGS="-mcpu=apple-m1 -fprofile-instr-generate -DMOTORSTORM_PGO_GEN=1" sh tools/build_macos_1080p60.sh
#   run it with LLVM_PROFILE_FILE=/path/%p.profraw (SIGTERM flushes, port/cli_main.cpp)
xcrun llvm-profdata merge -o pgo.profdata /path/*.profraw
BUILD_DIR=build/pgo PGO_PROFILE=$PWD/pgo.profdata sh tools/build_macos_1080p60.sh
codesign --force --sign - build/pgo/MotorStormRecomp
# Play
./tools/play-1080p60.command
```

`build/game/MotorStormRecomp` (`157,500,496 B`) is the installed Stage 4 binary. See the handoff above for its checksum, profile, and benchmarks.

## Benchmarks (tools/perf)

- `tools/perf/bench.sh NAME 4k [BINARY] [KEY=VAL..]`: the user's test config:
  1280x720 window (`PS3RECOMP_METAL_WINDOW`), 4K render (`RES_SCALE=3`),
  MSAA, 4096 shadows, 16x aniso, FXAA, Unlimited cap (`MOTORSTORM_VBLANK_HZ=240`).
- `tools/perf/bench.sh NAME cpu`: same window, 720p render, extras off: the
  CPU ceiling.
- `run_race.py`: the underlying runner (Bike + The Grizzly, OCR-verified HUD,
  `--start-after 140` lands at race clock ~56.6 s; the race starts ~83.4 s after
  launch, `fps.json` records it as `race_start_s`, and a start later than
  `--max-race-start` (86 s) or a WRONG WAY frame is rejected; `--sample-out` takes a
  `sample(1)` profile; `--extra-env` passes env).
- Frame trace: `PS3_FTRACE=1:<sec>:<file>` + `PS3_FTRACE_TRIGGER=<file>`
  (write `1` to arm) + `PS3_FTRACE_MIN_US=200` (0 halves FPS). Analyse with
  `frame_blockers.py <trace>`; span kinds are in
  `vendor/ps3recomp/include/ps3emu/ps3_ftrace.h`.
- `thread_self.py <sample.txt> run_guest` = main game thread profile.
- GPU busy: `PS3RECOMP_METAL_GPU_TIME=1` logs `[gpu time] busy=NN%`.
- GPU time per pass: run with `PS3RECOMP_METAL_LABELS=1` (encoders named
  `pass WxH xSAMPLES rtN cFMT:<load><store> z<load><store>`, load D/L/C =
  DontCare/Load/Clear, store D/S = DontCare/Store), attach
  `xcrun xctrace record --template 'Metal System Trace' --attach PID
  --time-limit 3s --output X.trace` in the race, then
  `python3 tools/perf/gpu_passes.py X.trace` (~20 s; caches XML exports
  next to the trace).
- Hitch noise: runs right after a build are unreliable; check `uptime`.

## Current numbers (The Grizzly, ~40 s into the race)

"Unlimited" below is `MOTORSTORM_VBLANK_HZ=240` (120 FPS ceiling, VSync off), what `bench.sh` still runs; since #105 that is the 120 FPS preset and menu Unlimited is 500 FPS.

For #424, alternating 720p menu runs on a 120 Hz ProMotion display measured
103.53 to 119.40 display FPS at the 120 FPS cap and 103.07 to 119.63 at the
144 FPS cap with VSync off. Metal presentation pacing applies to visible
windows at those caps and above. At the 144 FPS cap, guest FPS fell from
142.81 to 119.63 as drawable availability paced the guest.

| Config | FPS | Limit |
|---|---|---|
| 1440p, 60 cap, no PGO, combined runtime | 59.5 (min 55.9) | cap |
| 4K max, Unlimited, PGO | 56.4 | GPU 96-97% busy |
| 720p, Unlimited, `bench.sh cpu` (2026-12-09 evening build) | 78.4 (79.2 / 77.6) | CPU: main thread |
| 720p, Unlimited, `bench.sh cpu` (2026-12-12, runtime 70a2906b) | 86.0 (86.4 / 85.6); pre-B10 84.1; 5b297bb6 75.6 | CPU: render thread |
| 720p, Unlimited, `bench.sh cpu` (2026-12-13, runtime 4a4978a3, macOS 15) | 87.2 (87.11 / 87.27) | CPU: render thread |
| 720p, Unlimited, `bench.sh cpu` (2026-12-14, runtime 4a4978a3, macOS 27.2.1, `mediaanalysisd` load) | 86.5 (92.45 / 80.60, one 46.05 hitch); pre-macOS 27 bin 90.33 | CPU: render thread |
| 4K max, Unlimited, `bench.sh 4k` (after 2.9/2.10, macOS 15) | 63.9 (63.7 / 64.0) | GPU 94-99% busy |
| 4K max, Unlimited, `bench.sh 4k` (2026-12-14, runtime 4a4978a3, macOS 27.2.1) | 66.1 (66.50 / 65.67); pre-macOS 27 bin 66.56 | GPU 91-100% busy |
| 4K output, MetalFX Spatial 67% (`PS3_UPSCALER=spatial:0.67`) | 75.8 / 71.3 | GPU 97-98% busy |

On the Apple7 M1 Max with macOS 27.3, `[RSX metal] capabilities` reports `MetalFX spatial=1 temporal=1, frame interpolation=1, 10-bit output=1, sampler descriptor LOD bias=0`. That capability requires Apple10 or newer and the macOS 26 SDK and OS. Scene texture LOD bias uses the fragment shader on Apple7.

B2 production A/B on The Grizzly ran minimized, muted and Unlimited, with
two 18-sample runs per preset. FPS is the mean of both runs, with each run
in parentheses.

| Render | Original | Extended |
|---|---:|---:|
| 4K max | 62.05 (63.88 / 60.22) | 63.33 (64.50 / 62.16) |
| 720p CPU | 75.83 (74.06 / 77.60) | 75.94 (74.60 / 77.28) |

GPU setting costs at 4K (ablation, measured before the rescale fix):
MSAA ~10%, 16x aniso ~5%, 4096 vs 2048 shadows ~5%, FXAA ~0.

Main thread at 720p Unlimited (~15 ms frames): ~23% waiting (Havok
`sys_cond_wait` lr 0x00A8B330, plus the SPU job-wait spin `func_00CF7358` 15%);
SPU workers ~20% busy, Havok PPU threads ~12% busy (spinning in
`cellSyncMutexLock`). Hot functions: `func_00D18624` 2.4% (the game's AltiVec
memcpy), `func_00079CBC` 1.7%, `func_00A2ECAC` 1.6% (VMX math);
out-of-line `vm_*_mm` accessors ~7% (fixed in 6fe73e8, not yet measured);
`_tlv_get_addr` ~2% (thread-local icall cache in ppu_loader.cpp).

## History of this branch (what changed and why)

1. `53026f4` Port runtime onto upstream ps3recomp e85647a3 (WIP, 53 FPS).
2. `2438e22` The upstream merge had dropped most MotorStorm SPU/SPURS work
   (native SPURS mutex/cond, lock-free spurs_policy, striped locklines):
   pthread_rwlock contention cost ~4 FPS. Seam: `runtime/spu`, `libs/spurs`,
   `libs/sync` and the SPU lifter are the MotorStorm versions; everything else
   is upstream. PPU stores take range locklines; `spu_coh_reserve` publishes
   `g_spu_coh_bits` (upstream's inline reserved-line test reads it; NULL would
   silently break SPU reservations). Three God of War SPURS entry points are
   no-op stubs. Pass guards hash `tools/spu_lift_compat.old_form(...)`.
   Result 59.5 FPS (no PGO). Inline stores: upstream does it itself.
3. `0fc364e` Wreck-fire fix (VTC volume-texture de-tiling), user-confirmed.
4. `0f9a7a1` Menus paced to 60 FPS when the cap is lifted (they advance per
   frame); `frame_vblanks` defaults to 2 also when `MOTORSTORM_VBLANK_HZ` is
   set (at 0 the physics rescale was skipped and game speed followed FPS).
5. `6fe73e8` `PS3RECOMP_METAL_WINDOW=WxH`; always_inline PPU memory accessors.
6. `9841cea` `tools/perf` scripts.
7. 2026-12-09 `adb2d1b`, `05b4d10`: native copy for the game's memcpy, NEON
   vperm in the PPU lifter, PGO retrain: `bench.sh cpu` 75.3 -> 78.4.
8. 2026-12-09 TODO 1.1-1.3 (`722da17`): settings resolver + capability probe.
9. 2026-12-09 TODO 2.1: per-pass GPU breakdown (encoder labels,
   `gpu_passes.py`); MSAA copies stay "synced" after a flush, removing a
   full 4K import per frame (fragment 14.1 -> 13.1 ms/frame).
10. 2026-12-09 TODO 2.2/2.4: memoryless depth for passes that do not use
   depth; early command-buffer cuts moved to resolve boundaries; cube
   snapshots hoisted out of the scene pass. Fragment 13.1 -> 11.4 ms/frame,
   `bench.sh 4k` ~60 FPS.
11. 2026-12-10 TODO 2.9/2.10: present no longer flushes every MSAA target;
   our depth / colour resolves read MSAA in place; test-only passes keep the
   depth sync state. Transfers 5.7 -> 1 per frame, fragment 10.7 ms/frame,
   `bench.sh 4k` 63.9 FPS.
12. 2026-12-10 TODO 2.6: 10-bit output and texture LOD bias options (LOD
   bias then used `MTLSamplerDescriptor.lodBias` only; #469 added the shader path).
13. 2026-12-10 TODO 3.1-3.3: MetalFX Spatial upscaler with the HUD drawn at
   output resolution (split after the game's composite draw). 4K output from
   1440p: ~72-76 FPS vs 63.9 native.
14. 2026-12-10 Test runs minimized (`PS3RECOMP_METAL_BACKGROUND=min`, used
   by `bench.sh`).
15. 2026-12-10 B4: the game's 32x32 R8 noise tile (jitters the motion-blur
   taps, addressed in guest pixels) is stored render-scale times finer, so
   the dither stays per pixel instead of coarse grain. Waiting for M11.
16. 2026-12-10 TODO 2.7 (a): HUD textures upscaled once (clamped
   Catmull-Rom) and bound for the HUD draws after the split. Waiting for M12.
17. 2026-12-10 B3: VSync option, also at the Unlimited cap (the user's
   tearing). Waiting for M13.
18. 2026-12-10 B2: Detail Distance scales GroundRush Near/Far after either
    resource reader, ahead of cell selection and fade. A diagnostic check at
    the Grizzly bridge found no cell or instance limit hits in that segment.
    Production screenshots show farther grass in Extended, with slight
    camera yaw differences. Local A/B image:
    `~/Developer/motorstorm-work/b2-probe/production-grizzly-detail.jpg`.
    At the 60 FPS cap with Extended, the run reached the race HUD, paused,
    confirmed Quit Race, and used Play to reach the Coyote Rage 3-lap HUD.
    M14 covers preset persistence, broader terrain detail, wreck and feel.
19. 2026-12-10 B7: audio offered as stereo only plus a peak limiter on the
    final mix (the 7.1 fold hard-clipped 14.7% of race samples). Waiting
    for M16.
20. 2026-12-10 2.7 follow-up: HUD text crisper (edge-adaptive HUD upscale,
    8192 cap so 2048 font atlases get 3x at 4K). Timer/POS edge gradient
    at 4K +34% / +25%. Waiting for M12.

## Runtime switches and options (macOS)

View menu items are saved in the `com.motorstorm.ps3recomp` defaults suite;
the env var overrides the saved value. "Off" switches exist for A/B tests.
Rows tagged `#105`, `#181`, `#209`, `#215` or `#219` (along with `#110` PR `#487`, Stage 3 PR `#492`, `#369` PR `#496`, and `#52` PR `#502`) are all included in the installed Stage 4 game.

| Menu / env | What | Default |
|---|---|---|
| Upscaler (restart), `PS3_UPSCALER=off\|spatial[:ratio]` | MetalFX Spatial, HUD at output res | off |
| Sharper HUD Text, `PS3_HUD_SHARP` | upscaled HUD textures | on |
| VSync (No Tearing), `PS3_VSYNC` | `displaySyncEnabled` at every cap; locked on with Match Display (#105) | on |
| Frame Rate (live), `MOTORSTORM_VBLANK_HZ` (30–1000, = 2x FPS) | 30/60/90/120/144/240, Match Display (VSync), Unlimited (500 FPS max) (#105) | 60 |
| Detail Distance (restart), `MOTORSTORM_DETAIL_DISTANCE` | GroundRush range, Original (`1`), Extended (`1.5`), or Far (`2`) | Original |
| Motion Blur (live), `PS3_MOTION_BLUR` / `MOTORSTORM_MOTION_BLUR` | Scales/clears packed half2 velocity `rt[1]` post-MetalFX (`0`–`200%`, 25% steps; `100%` skips dispatch) | 100% |
| Field of View (live), `PS3_FOV` / `MOTORSTORM_FOV` | Tangent-ratio PPU `func_0027AE30` bounds-checked hook (`0` = `63° (Default)`, `50°`–`120°` presets; `50`–`130` custom, `63.28°` base HFOV; `MOTORSTORM_FOV_LOG=1` logs) | 63° (Default) |
| `MOTORSTORM_RETAIL_PHYSICS_PARITY=1` (no menu) | retail contact support and grid hold, which depend on the frame rate (#358, #441, #425) | off |
| `PS3_AUDIO_CHANNELS=2\|6\|8` (no menu) | LPCM channels offered to the game | 2 |
| `PS3_AUDIO_LIMIT=0` (no menu) | disables the final-mix peak limiter | on |
| 10-bit Output (restart), `PS3_10BIT` | BGR10A2 drawable | off |
| Texture LOD Bias, `PS3_TEX_MIP_BIAS` / `PS3_LOD_BIAS` | `PS3_TEX_MIP_BIAS` accepts `auto` or a finite decimal clamped to −1 through 0. It takes precedence over `PS3_LOD_BIAS` and the saved option. Uses a sampler descriptor for eligible taps on Apple10+ with macOS 26+, and a fragment shader on older GPUs and for units that mix implicit and explicit taps. | Auto |
| `PS3_DUMP_TEXTURES_DIR`, `PS3_HD_TEX_DIR`, `PS3_HD_TEX_BUDGET_MB` (no menu) | Existing directories for texture dumps (`<key>.rsxdump`, `manifest.jsonl`) and 2x BC7 replacements (`<key>.rsxbc7`) of static scene textures; GPU memory cap for replacements, 1 to 4096. File formats: `libs/video/rsx_hd_textures.h`; make packs with `tools/texture_pack/` ([`docs/RSX-PIPELINE.md`](docs/RSX-PIPELINE.md#310-hd-texture-packs-dump---upscale---load-469)) (#469) | off, off, 256 |
| `RSX_METAL_MSAA_KEEP=0` | MSAA copies not kept synced (2.1) | on |
| `RSX_METAL_MSAA_DIRECT=0` | resolves read packed, not MSAA (2.9) | on |
| `RSX_METAL_DEPTH_DUMMY=0` | no memoryless depth (2.2) | on |
| `RSX_METAL_DEPTH_PFV=1` | PixelFormatView on every MSAA depth twin, as in #180 (default: only twins with stencil writes, #209) | off |
| `RSX_METAL_PARTICLE_DEPTH_PFV=1` | PixelFormatView kept on the promoted particle zeta (#215) | off |
| `RSX_METAL_PARTICLE_MAX_SCALE=1.5\|2\|3` | particle chain scale cap (4K: 1920x1080, 2560x1440 + bilateral, native) | native through 4K |
| `RSX_METAL_SNAPSHOT_POOL=0` | new texture per snapshot, no pool (#219) | on |
| `RSX_METAL_HUD_RAMP_SKIP=0` | boost-gauge ramp and mask upscaled as before (#181) | on |
| `RSX_METAL_SHADOW_GATHER=0` | four samples per linear single-level shadow lookup instead of one Gather (final binary, 4 pairs on AC: 4K GPU time -0.348 ms/frame, lower in 4/4, and 87.7 -> 90.6 FPS with Gather, higher in 3/4, both 95% CIs include zero; `cpu` no measurable FPS change. Earlier build, before the level-0 pin: QHD GPU time -0.324 ms/frame, lower in 4/4, no measurable FPS change) | on (iOS off) |
| `RSX_METAL_HOIST_SNAPSHOTS=0` | no cube snapshot hoist (2.4) | on |
| `RSX_METAL_EARLY_ANYWHERE=1` | old early command-buffer cut (2.4) | off |
| `RSX_METAL_FINE_NOISE=0` | coarse noise tile as before (B4) | on |
| `PS3RECOMP_METAL_LABELS=1` | encoder labels for traces | off |
| `PS3RECOMP_METAL_BACKGROUND=min` | window starts minimized | off (bench: on) |
| `PS3RECOMP_METAL_DISABLE=a,b` | force-disable capabilities | none |

Tests: `sh tools/test_macos_display_layout.sh` (settings resolver),
`sh tools/test_metal_depth_ms_resolve.sh` (in-place MSAA resolves, GPU),
`python3 tools/test_native_copy.py`, `python3 tools/test_ppu_vperm.py`.
`tools/test_metal_depth_ms_resolve.sh` does not compile now (#202, #242);
`tools/test_metal_bias.sh` works again (#170) and runs in `tools/test_runtime.sh`.


## Known facts worth not rediscovering

- Rendering (race frame): shadow map -> depth prepass -> main MRT pass ->
  lighting pass -> 320x180 soft particles (own downsampled depth) -> bloom
  chain (FP16) -> composite into the display surface (one opaque draw
  sampling render targets) -> HUD draws (guest textures only). The 3D scene
  is rendered transposed (portrait 720x1280 guest, 2x MSAA packed as
  1440x1280) and rotated back by the composite (`tc0.zx`).
- Camera: scene VS `clip = M(c64..c67) x (world - c68)`; object matrix
  c256..c259; `vp_posoffset` is c513 (TODO 3.4 notes).
- Analysis tools: `tools/perf/gpu_passes.py X.trace [--sequence]` (needs
  `PS3RECOMP_METAL_LABELS=1`), `RSX_ENGINE_PASS_DUMP*` (per-pass images and
  per-draw lines), `RSX_ENGINE_SHADER_DUMP=<dir>` (translated shaders).

- In-race speed: `motorstorm_fixed_delta` rescales the game's 33.3 ms step to
  the real frame time (capped at 33.3 ms, smoothed 1/8 per flip); the countdown uses
  `motorstorm_frame_ticks` (`port/main.cpp`).
- The "MSAA" option is the game's own RSX 2x diagonal MSAA mapped to real
  2-sample textures that the game's shaders read back (not memoryless).
- At 4K max the GPU is bandwidth-bound: the 2x MSAA scene splits into ~9
  render passes per frame (MRT changes, 4 depth resolves, a cube snapshot,
  MSAA -> packed transfers when the scene is sampled), each reloading and
  re-storing color + depth. Details: `MACOS-PERF-BACKLOG.md` "GPU passes".
- Render scale applies to every guest target including the backbuffer; the
  HUD is drawn there from 720p textures, so it is soft at 4K.
- Settings live in an `NSUserDefaults` suite with env overrides and macOS
  menu-bar submenus (`rsx_metal_backend.m`, parsers in
  `rsx_metal_display_layout.h`).
- Spin waits beat parking for SPU jobs (parking: 20 vs 2-5 long frames).
- The SPU lifter output must match the SPU runtime (`SPU_DIRECT`,
  `drain_ret_pc` are upstream-runtime features not in the MotorStorm core).
