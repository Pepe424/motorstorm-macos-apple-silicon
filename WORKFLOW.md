workflow_version: 3

# Multi-agent workflow

## Roles

Antigravity is the orchestrator. It alone talks with the user, plans work, assigns tasks, reviews outcomes, pushes topic branches to `origin`, and merges PRs into protected `main`.

Executors (Codex Sol, Claude Opus/Sonnet/Haiku, and Gemini via `agy`) run tasks headless inside their assigned task branch and worktree only. Executors never merge or push.

When the orchestrator merges or squashes an executor branch, it preserves every `Co-Authored-By:` trailer from all AIs that designed, implemented, or reviewed the work so GitHub shows full team attribution.

## Quality gates

Every change passes the same quality gates regardless of which model produced it:

1. Relevant unit and runtime tests pass.
2. Independent review by a different agent in a fresh session (fixes resume the original executor session so the author fixes its own findings).
3. Performance changes require a fair interleaved A/B benchmark under matching conditions.

## Sessions

Reuse an existing session (`--session reuse:<id>`) only when the next task touches the same code area, the session is below roughly half its context window, and its last task did not fail. Otherwise start `--session new`.

Always compact before reusing a session. `run_task.py` runs headless `/compact` automatically for `claude` and `agy`. Because `codex exec` does not support headless compaction, `run_task.py` falls back to starting a new Codex session seeded with `result.md`.

## Orchestrator context budget

Every orchestrator turn re-sends its whole conversation, so its cost grows with the square of its length. Keep the orchestrator a thin dispatcher in one long-lived session (the one with Remote Control):

- Never build, benchmark, capture, debug or investigate code inline. Delegate all of it through `run_task.py`; each run is a fresh headless process.
- Read only `result.md` and short excerpts of output (`tail -20`, `grep FAIL`). Never read whole transcripts, `<run_id>.out` files or build logs. Use no screenshots or images.
- Send long command output to a file (`> log 2>&1`) and read only the excerpt.
- Do not poll. Wait for the run to exit, or check once with a long timeout.
- Run at medium effort. Follow the executor defaults below when dispatching.
- After each finished task, update `HANDOFF.md`, then `/compact`. This keeps Remote Control connected. Antigravity prints no confirmation after /compact; re-read HANDOFF.md afterwards.
- Hard cap: auto-compaction at 150k tokens; if it is off, `/compact` manually past 150k.
- Keep one long-lived orchestrator chat in a terminal with Remote Control, no background daemon: `AGY_CLI_AUTO_COMPACT_OVERRIDE=150K agy -c --remote-control` (`-c` continues the same chat). Auto-compaction caps it at 150k tokens.

## Defaults

| Model or harness | Default |
| --- | --- |
| Codex Sol (`gpt-6.2-sol`) | `low` for small, bounded tasks. `medium` for medium or complex tasks. Never `high`. |
| Claude (`haiku`, `sonnet`, `opus`) | `medium`. Pick the model by difficulty from the table below. |
| Antigravity (`agy`) | `medium`. |
| Gemini | Long-context reading of generated C, Ghidra exports, and traces. |

Pick the cheapest model that fits the work:

| Work | Model |
| --- | --- |
| Builds, log summaries | Claude Haiku 5.5 (`haiku`) |
| Benchmark runs | Codex Sol at `low` (82% pass, n=11; Haiku 50%, n=8) |
| Docs, simple tests, small fixes, small reviews | Claude Sonnet 5.5 (`sonnet`), or Codex Sol at `low` |
| Lifter, memory and locking code, Metal bugs, unclear causes | Claude Opus 5.6 (`claude-opus-5-6`) at `medium`, or Codex Sol at `medium` |

Measured basis (`review_runs.py`, 2026-12-30): small reviews Sonnet 100% pass n=14; heavy `impl` Opus 5.6 83% n=12, Sol medium 94% n=18. Builds and docs have n<5 per model, so they stay unchanged.

If a cheaper model fails a task once, mark the run (`--outcome escalated --cause "<failure>"`) and give the task to Opus or Sol at `medium`. Do not retry it on the cheaper model. A run stopped by a usage limit or a stall is not a model failure.

Never pass `--max-wall` unless the user explicitly asks for it.

The runner closes the agent's stdin and kills a run that shows no output, no CPU use and no process change for 15 minutes (`--stall-timeout`, exit 125). With `--needs-lock` it also kills children that outlive the agent. Exit 125 is a failed run: find the cause, then relaunch. After every launch, confirm once within two minutes that the agent has a network connection or a growing session log.

## Running a task

Task files, result notes, logs, and the global lock live outside the repository under `~/Developer/motorstorm-work/`:

- Task files, outputs, and notes: `~/Developer/motorstorm-work/agent-tasks/<task-id>/task.md`, `<run_id>.out`, and `result.md`
- Append-only log: `~/Developer/motorstorm-work/agent-log/runs.jsonl`
- Global hardware lock: `~/Developer/motorstorm-work/agent-lock`

Launch an executor run:

```sh
python3 tools/agents/run_task.py \
  --task <task-id> --step <step> --task-type <type> \
  --agent codex|claude|agy --model <model> --effort <effort> \
  [--session new|reuse:<id>] [--worktree <path>] [--needs-lock]
```

Pass `--needs-lock` for builds, game runs, benchmarks, and Metal tests so GPU/benchmark runs never overlap builds or concurrent runs on this Mac.

Repeat `--add-dir <path>` for extra workspace directories on Claude, Codex, or Antigravity. Treat paths listed as read-only in the task as read-only even when the harness grants write access. Repeat `--allow-tools <spec>` on Claude to allow tool permission specs such as `'Bash(git diff *)'`. Other harnesses reject `--allow-tools`.

Pass `--no-sandbox` on Codex when the task needs Metal, game runs, `ps`, or commits from a linked worktree. The default `workspace-write` sandbox blocks these. Keep the sandbox for reviews that only read and run unit tests. Other harnesses reject `--no-sandbox`.

Record orchestrator token counts in `runs.jsonl` with `--orchestrator-usage`. Supply a task ID and non-negative integer counts:

```sh
python3 tools/agents/run_task.py --orchestrator-usage --task <task-id> \
  --tokens-in <int> --tokens-out <int> [--model <name>] [--note <text>]
```

After reading `result.md` and decisive excerpts from `<run_id>.out`, record the outcome in `runs.jsonl`:

```sh
python3 tools/agents/run_task.py --mark <run_id> --outcome kept|fixed|rejected|escalated|limit [--cause "<reason>"]
```

Provide `--cause` for every outcome other than `kept` (`fixed`, `rejected`, `escalated`, `limit`).

## Standing rules

- Never run `lldb` (or other macOS Developer Tools attach/profile commands that can trigger a password prompt) inside a headless executor session. If debugging needs `lldb`, stop and record the exact command in `result.md` so the orchestrator notifies the user before running it.
- Run `pgrep -x MotorStormRecomp` before any game run, and never kill a game process you did not start.
- Never commit or push secrets, game files, or game-derived data (including Ghidra outputs, local task files, or run logs).
- Leave iOS work and the `port/macos-baseline.json` / `build/macos-stable` macOS snapshot untouched unless explicitly tasked.
- Open one standalone GitHub issue per finding from work or review. Include context, label guesses, pass the body via `gh --body-file`, and read the posted issue back.
- Keep performance changes only for a real gain on the same machine and scene. Alternate A/B/A/B with at least two runs each. Discard disturbed runs and explain why. Probes and bisects provide evidence and cannot alone prove a single-line cause.
- Keep output short with `tail`, `grep`, or line ranges. Never dump logs, traces, or generated code. Compare images by numbers first and use at most two crops of 768 px or less per side. Wait with one blocking call and never short-poll.
- A still capture proves neither a hang nor progress. Check frame and present counters and logs first. Keep screenshots outside timed benchmark windows.
- A green exit code alone proves nothing. Grep both baseline and change logs for failure signatures, report checks not run, and treat `SKIPPED` as not a pass.
- Use `graphify` for repository navigation, `ponytail` for minimal complete edits, and `caveman` for agent-to-agent chat. Write task files and result notes in plain sentences.
- Executors never merge or push; only the orchestrator pushes topic branches to `origin` and merges via PR into protected `main`.
- Add `Co-Authored-By:` trailers on every commit for every participating AI so GitHub shows solo or multi-AI attribution: `Co-Authored-By: Antigravity <200291788+gemini-code-assist@users.noreply.github.com>`, `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>` (or exact Claude model `Claude Sonnet 5.5` / `Claude Haiku 5.5`), and `Co-Authored-By: Codex <codex@openai.com>`. Place all `Co-Authored-By:` lines consecutively in the single final paragraph with one blank line above them and zero blank lines between them (`git commit --trailer` or `-F`; never separate `-m` per trailer), and include every AI that designed, implemented, or reviewed the commit.

## Offline log review

`python3 tools/agents/review_runs.py [--since <date>] [--workflow-version <v>] [--min-samples 3] [--json]` joins each run with its final mark and prints a routing table by `(task_type, agent, model, effort)`, failure signatures ranked by count and wasted cost and wall time, and advice for this file and `tools/agents/templates/task.md`. Pass rate is `kept / (kept + rejected + escalated)`; `limit` runs are counted apart so quota stops do not penalise a model. It only prints proposals: the orchestrator reviews them and the user approves any edit.

Every N tasks (distinct task ids over the whole log; filters do not apply), run `python3 tools/agents/review_runs.py --every N` (prints a banner only when due), then `--update-stamp` after reviewing.

## Later (off in v1)

The following additions are deferred until enough logged runs exist to evaluate them from measurements:

- Head-to-head runs on small bounded tasks.
- Evaluating `rtk` output compression.
