# MotorStorm: rules for every AI agent

This is the one rules file for all agents (Claude Code, Codex, Antigravity,
Gemini). `CLAUDE.md` and `GEMINI.md` are symlinks to it. Change rules only
here.
User instructions in the conversation override this file.

Project standard (user, 2026-12-10): make it perfect, whatever it costs:
code quality, image quality and speed. Effort or difficulty is never a
reason to defer, downscope or take an approximation; pick the correct,
complete solution (e.g. real per-object motion vectors, not camera-only)
and implement it cleanly, with verification numbers.

## 1. Read first

1. `MACOS-SUMMARY.md`: goal, current state, numbers, history, build and
   benchmark commands.
2. `MACOS-TODO.md`: index of open GitHub issues (details are in the issue). Every item is mandatory; work in its
   order unless the user says otherwise.
3. `README.md` (macOS build and run); `docs/UPSTREAM-README.md` (Xcode app
   and iOS) before changing code or Xcode settings.

## 2. Workspace layout

One repo, fixed paths, so every agent works in the same space.

| Path | Purpose |
|---|---|
| `~/Developer/motorstorm-ps3` | main checkout, branch `main`; holds `game/` and the iOS working tree. Do not switch its branch or touch its uncommitted files from macOS work. |
| `~/Developer/motorstorm-ps3/vendor/ps3recomp` | the single git home of every ps3recomp runtime branch (`macos/dev` = the macOS runtime) |
| `~/Developer/motorstorm-worktrees/macos` | git worktree, branch `macos/dev`: all macOS work. Its `vendor/ps3recomp` is a worktree of the runtime repo on branch `macos/dev`; `game` links to the main checkout. |
| `~/Developer/motorstorm-work` | outside git: `bench/` (benchmark output), `traces/`, `profiles/` (PGO .profdata), `logs/` |

- Never create work trees, clones or scratch files under `/tmp` (wiped on
  reboot); use `~/Developer/motorstorm-work`.
- Need a parallel experiment? `git worktree add ~/Developer/motorstorm-worktrees/<name> -b <topic> macos/dev`,
  merge back into `macos/dev`, then remove the worktree.
- Parallel sessions (only when the user asks; one per worktree): each
  session writes only in its own worktree and its own `vendor/ps3recomp`
  branch, builds into its own `build/` (copy `port/recompiled`, `port/spu`,
  `gamedata`, `build/ocr_frame` with `cp -c`; link `game`), and edits only
  its own TODO items. When done: fast-forward the runtime branch, then the
  repo branch into `macos/dev`, regenerate the patch
  (`tools/export_runtime_patch.py`), remove the worktree in both repos.

## 3. Platform boundary (macOS / iOS)

- An iOS task does not authorize changes to macOS behavior or build settings.
  A macOS task must likewise preserve unrelated iOS work.
- macOS uses the commit in `port/macos-baseline.json`, restored by
  `tools/build_macos_runtime.py` into `build/macos-stable/source`, with its own
  runtime, generators, generated PPU/SPU sources, libraries and object files.
- Treat that generated macOS snapshot as immutable. Do not edit it in place,
  bypass its checksum guard, or point its build at the live development tree.
- iOS uses the working-tree `port/`, `vendor/ps3recomp`, generated sources and
  `patches/ps3recomp-local.patch`, built by `tools/build_xcode_runtime.py` into
  `build/ios-game/<sdk>`. These are not the macOS engine sources.
- Do not share generated sources, build caches or link-response files between
  platforms. Platform-specific launch defaults must remain independent.
- The shared Xcode project contains both targets. Edit only the intended
  target's settings, build phases and scheme; avoid project-wide changes that
  affect the other target. Apply the same care to shared Python/shell helpers.
- Do not automatically advance the macOS baseline to HEAD or import iOS
  optimizations into it. Promoting a new engine baseline requires a task that
  explicitly includes macOS, separate review and macOS gameplay validation.
- For authorized macOS app/build fixes, use the macOS app entry point or the
  dedicated builder/options layer. `tools/macos_runtime_options.cmake` carries
  the runtime-C-only `-fno-common` alignment fix; iOS must not load this include.
- Preserve the other platform's uncommitted work. Do not reset, overwrite or
  discard it when restoring or fixing one platform.

## 4. Git

- Branches: `main` (stable), `macos/dev` (macOS work), short-lived topic
  branches from `macos/dev`. Finished or abandoned lines become `archive/*`
  tags, not branches.
- One logical change per commit. The message says what changed, why, and what
  was verified (numbers) or explicitly "built, not benchmarked".
- End commit messages with your agent's attribution trailer (Claude Code:
  `Co-Authored-By:` and `Claude-Session:` lines).
- Runtime changes: commit in `vendor/ps3recomp` (branch `macos/dev`), then
  regenerate `patches/ps3recomp-local.patch`, verify it with
  `git apply --reverse --check`, and commit it in the repo in the same step
  (command in `MACOS-SUMMARY.md`).
- Remotes: `fork` = `github.com/Pepe424/motorstorm-macos-apple-silicon`
  (the user's public fork; `macos/dev` tracks `fork/macos/dev`), `origin` =
  `github.com/nossramo/motorstorm-ps3` (upstream, read-only for us).
- Only the orchestrator pushes `macos/dev` to `fork`, when the user asks.
  Executors never merge or push. Never push to `origin` or publish secrets,
  game files or game-derived data. Never force-push, rewrite pushed history,
  or delete branches/tags without asking.
- Never discard uncommitted work you did not create: commit it as found (say
  so in the message) or ask.

## 5. Code

- Guard macOS-only code with `#if !TARGET_OS_IPHONE` (C files include
  `<TargetConditionals.h>`; an undefined macro counts as 0 and would enable
  the code on iOS).
- Keep the 60 FPS mode working: `MOTORSTORM_VBLANK_HZ=119.88` with
  `MOTORSTORM_FRAME_VBLANKS=2`. Game speed must stay real-time at every frame
  rate (`motorstorm_fixed_delta`, `motorstorm_frame_ticks`, menu pacing in
  `port/main.cpp`).
- Generated-code passes are guarded by hashes of the lifted code; never just
  update a hash. Re-audit the code (see `tools/spu_lift_compat.py`) and say
  what you checked.
- New options follow the settings table and compatibility matrix
  (`MACOS-TODO.md` Phase 1): env override, saved preference, runtime fallback.
- Never return made-up success from an unimplemented HLE or syscall stub;
  log it loudly and open a GitHub issue.
- Every new non-trivial piece of logic gets a small test or self-check.
- Match the surrounding code's style and comment density; comments explain
  why, not what.

## 6. Testing and benchmarking

- Run the game only through `tools/perf/` or `tools/play-1080p60.command`;
  automated runs always with `PS3_MUTE=1` (the runners set it).
- Check `pgrep -x MotorStormRecomp` before every game run. If another run is
  active, wait for it to finish. Stop only the game process you started, by
  PID, after each test. Never kill a process you did not start.
- Standard benchmarks: `tools/perf/bench.sh <name> 4k` (1280x720 window, 4K
  render, all GPU settings, Unlimited) and `tools/perf/bench.sh <name> cpu`.
  Two runs each, same race point, idle machine (`uptime`; never right after a
  build or while another agent builds).
- Correctness after engine/gameplay changes: race to the HUD, menus, an
  overboost wreck, Quit Race, a second race. Rendering changes: pixel-diff
  frame dumps.
- Only the user's play-test confirms feel (shake, steering, speed); say when
  something still needs it.
- Debuggers and macOS Developer Tools auth (`lldb`): never launch `lldb` unattended or inside a headless executor. Check `DevToolsSecurity -status` before running `lldb`; if Developer Mode is disabled, notify the user in chat first that macOS will request their password, and set a short notification timeout (30 s) so any unexpected password prompt alerts the user right away instead of hanging.

## 6a. Token economy (mandatory)

Every agent turn re-sends the whole conversation, so waiting and images
dominate cost (a 2026-12-10 Codex session: 65M input tokens for 71K output,
mostly 45 s sleep polls and 30 screenshots kept in a 325K context).

- Start in `~/Developer/motorstorm-worktrees/macos` or the worktree your task
  names (the main checkout has a different AGENTS.md). One session per TODO item; start a new session or
  compact when the context passes ~150K tokens. Before ending a session,
  leave the state in the issue (comment), `MACOS-TODO.md` / `MACOS-SUMMARY.md` so the next one
  needs no history.
- Multi-agent work follows `~/Developer/motorstorm-ps3/WORKFLOW.md` (v3).
  Executors started by `run_task.py` work only in their assigned task
  worktree and branch.
- Wait for long commands (build ~3-5 min, `bench.sh` ~4 min, a race capture
  ~2.5 min) with one blocking call and a long timeout (up to 10 min). Never
  poll with sleep/wait loops shorter than 5 minutes, never wait on another
  agent with short timeouts.
- Images: compare frames with numbers first (pixel diff, crop mean/variance,
  OCR). Look at an image only when a number cannot answer the question: one
  small crop (<= 768 px), at most two per question, not kept across many
  turns.
- Keep command output short: `tail`, `grep`, `head -c`; never print logs,
  traces or generated code whole. Read files by line range.
- Do not re-read files or re-run commands whose result is already in the
  conversation.

## 7. Reporting

- Report what was measured, with numbers, and what was not. "Built, not
  benchmarked" and "not play-tested" are valid states; never imply more.
- If a result contradicts an earlier claim, say so plainly.

## 8. Docs

- Work items live in GitHub issues on the fork
  (`gh issue ... -R Pepe424/motorstorm-macos-apple-silicon`); `MACOS-TODO.md`
  is only the index of open ones (one line each, linked).
- New bug or feature found while working: open an issue (label `bug` or
  `enhancement` + phase label) and add its index line, in the same commit
  as related work or right away.
- Progress and results (numbers, commits) go into issue comments, not the
  docs. When an item lands: comment the result; if it needs a play-test,
  open a `manual-test` issue that links it.
- Close an issue only when done and verified (tests/benchmarks, and the
  user's report for `manual-test`); then remove its index line. Done work
  never stays in `MACOS-TODO.md`.
- Update `MACOS-SUMMARY.md` whenever paths, numbers, the current binary or
  the branch history change (short; details belong in the issue).
- Long measurement logs go to `MACOS-PERF-BACKLOG.md`.
- Never put game files, game-derived data or secrets in issues (public).

## 9. Validation when changing the boundary or macOS build

- Run `python3 tools/build_macos_runtime.py --check` to verify the baseline.
- After building macOS, run `python3 tools/test_macos_isolation.py --compiled`
  to check the actual compile/link dependencies and the alignment-fix scope.
- Build the affected Xcode target. A successful build/startup is not proof of
  correct race performance; test gameplay when engine/gameplay behavior changes
  and report precisely what was verified.

## 10. graphify

This project has a knowledge graph at graphify-out/ with god nodes, community structure, and cross-file relationships.

When the user types `/graphify`, use the installed graphify skill or instructions before doing anything else.

Rules:
- When graphify-out/graph.json exists, run `graphify query "<question>"` before your first grep, search or source-file read for a codebase question, and put this rule in every subagent prompt that explores code. Read raw files only for lines the graph or an earlier read already located. Use `graphify path "<A>" "<B>"` for relationships and `graphify explain "<concept>"` for focused concepts. When the answer is under a Markdown heading, `graphify section "<heading>"` prints that section's text, so the .md need not be opened. These return a scoped subgraph, usually much smaller than GRAPH_REPORT.md or raw grep output.
- Dirty graphify-out/ files are expected after hooks or incremental updates; dirty graph files are not a reason to skip graphify. Only skip graphify if the task is about stale or incorrect graph output, or the user explicitly says not to use it.
- If graphify-out/wiki/index.md exists, use it for broad navigation instead of raw source browsing.
- Read graphify-out/GRAPH_REPORT.md only for broad architecture review or when query/path/explain do not surface enough context.
- After modifying code, run `graphify update .` to keep the graph current (AST-only, no API cost).
- A committed graphify-out/graph.json is rewritten whole on every build, so a large diff to it in a pull request is expected. Do not flag it as churn or suggest skipping the graph rebuild or its hooks.
