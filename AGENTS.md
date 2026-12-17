# MotorStorm: rules for every AI agent

This is the single rules file for all agents (`CLAUDE.md` and `GEMINI.md` symlink here). Change rules only here. User instructions in conversation override this file.

Project standard (user, 2026-12-10): make it perfect, whatever it costs — code quality, image quality, and speed. Pick the complete, verified solution with real numbers; never defer or approximate for difficulty.

## 1. Orchestrator (Antigravity) hard rules

- Delegate all builds, benchmarks, captures, and investigations through `tools/agents/run_task.py`.
- Read only `result.md` and short `tail` or `grep` excerpts. Never inspect screenshots, full logs, `<run_id>.out`, or transcripts inline.
- Do not poll; wait with one long timeout. Run at medium effort.
- After each finished task, update `HANDOFF.md`, then `/compact`. Antigravity prints no confirmation after `/compact`; re-read `HANDOFF.md` afterwards.
- See [`WORKFLOW.md`](WORKFLOW.md) for executor defaults, session reuse, `--needs-lock`, and standing rules.

## 2. Read first & style

1. `MACOS-SUMMARY.md`: current state, numbers, build and benchmark commands.
2. `MACOS-TODO.md`: open GitHub issues index (one line each; work in Execution Plan order unless user overrides).
3. `README.md` and `docs/`: standalone architecture, RSX pipeline, CPU/SPU, patches, and `docs/IOS.md` (iOS future option).

- Ownership: Antigravity owns orchestration, PRs, merges, and pushes. Executors (Codex, Claude, Gemini) own only their assigned task branch and worktree; they never merge or push.
- Style: Ponytail full in code (smallest complete verified change), Caveman full in user chat. Never run `lldb` or Developer Tools attach commands unattended: check `DevToolsSecurity -status` first, warn the user before any password prompt, and use a 30s notification timeout.

## 3. Workspace layout & platform boundary

| Path | Purpose |
|---|---|
| `~/Developer/motorstorm-worktrees/macos` | Active development worktree on `main` (`vendor/ps3recomp` worktree on local `main`; `game` -> `~/Developer/motorstorm-ps3/game`). |
| `~/Developer/motorstorm-ps3` | Local iOS checkout on `ios/wip`; holds `game/`, `HANDOFF.md`, and the `vendor/ps3recomp` git store. Preserve uncommitted iOS work there untouched. |
| `~/Developer/motorstorm-work` | Outside git: `bench/`, `traces/`, `profiles/`, `logs/`, `agent-tasks/`, `agent-log/`. Never put scratch/clones in `/tmp`. |

- Parallel work: create isolated worktrees via `git worktree add ~/Developer/motorstorm-worktrees/<topic> -b <topic> main` and pass them to `run_task.py`.
- Keep macOS and iOS strictly separate; iOS stays preserved as a future option (`docs/IOS.md`). Never share generated sources, build caches, or target-specific launch/Xcode settings across platforms.
- Treat `port/macos-baseline.json` and `build/macos-stable/source` as immutable unless explicitly tasked to promote a macOS baseline.
- Validation for build/boundary changes: run `python3 tools/build_macos_runtime.py --check` and `python3 tools/test_macos_isolation.py --compiled`.

## 4. Git & GitHub PR workflow

- `origin` = `https://github.com/Pepe424/motorstorm-macos-apple-silicon.git`. `main` is the default protected branch; land changes via short-lived topic branches (`<type>/<topic>`) and GitHub PRs merged by the orchestrator (never force-push `main`; `archive/*` tags hold historical lines).
- One logical change per commit: state what changed, why, and verified numbers (or "built, not benchmarked").
- End commit messages with `Co-Authored-By:` trailers for every participating AI (design, implementation, review).
- Runtime changes (`vendor/ps3recomp`): commit on its local `main`, regenerate `patches/ps3recomp-local.patch` via `python3 tools/export_runtime_patch.py` (`git apply --reverse --check` verified), and commit the patch in the topic branch.
- Never commit or push game files, game-derived data, Ghidra exports, secrets, or local `~/Developer/motorstorm-work/` logs.

## 5. Code, testing & benchmarks

- Guard macOS-only C/ObjC code with `#if !TARGET_OS_IPHONE` after `#include <TargetConditionals.h>`.
- Keep 60 FPS (`MOTORSTORM_VBLANK_HZ=119.88`, `MOTORSTORM_FRAME_VBLANKS=2`) and real-time speed at every frame rate (`motorstorm_fixed_delta`, `motorstorm_frame_ticks`, menu pacing in `port/main.cpp`).
- Re-audit lifted code hashes (`tools/spu_lift_compat.py`) before updating guards; never return fake success from unimplemented HLE/syscall stubs (log loudly and file an issue). Add small tests for new non-trivial logic.
- Run games only via `tools/perf/` or `tools/play-1080p60.command` (`PS3_MUTE=1`). Run `pgrep -x MotorStormRecomp` before every launch, wait if active, and stop only your own PID.
- Benchmarks: alternate A/B/A/B (at least 2 runs each on an idle machine, never during builds) via `tools/perf/bench.sh <name> 4k` and `cpu`. Report measured numbers plainly and note what needs user play-testing.
- Keep output bounded (`tail`, `grep`, line ranges) and compare frames numerically before inspecting up to two `<= 768 px` crops.

## 6. Issues, docs & graphify

- Track open work in GitHub issues on `origin`; create issues standalone with `--body-file` and read back; `MACOS-TODO.md` lists only open issues.
- Update `MACOS-SUMMARY.md` when paths, binaries, or key numbers change; put long logs in `MACOS-PERF-BACKLOG.md`; close issues only after verification and remove them from `MACOS-TODO.md`.
- `graphify`: treat `graphify-out/` as a map, not proof (confirm absence in source). When `graphify-out/graph.json` exists, run `graphify query "<question>"` (or `path`/`explain`/`section`) before your first grep/read, read `GRAPH_REPORT.md` only when scoped queries lack context, and run `graphify update .` after code changes.
