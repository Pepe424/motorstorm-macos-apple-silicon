# Multi-agent workflow: base setup

Date: 2026-12-16. Status: draft for user approval.

## Intent

Develop the MotorStorm port with a context-, cost- and time-efficient
multi-agent workflow, and improve that workflow over time from measurements
instead of guesses. This document covers the **base**: roles, rules, a runner
that records every run, and the log. The optimisation loop (routing reviews,
head-to-head runs, rtk trial) is designed here but switched on later.

## Goals

- Antigravity orchestrator talks with the user, plans, assigns, merges, pushes.
- Executors (Codex Sol, Claude Opus/Sonnet/Haiku, Gemini 4 Neon/Hydrogen/Carbon)
  run tasks headless, each with a chosen model and effort.
- Every executor run produces one exact log record (model, effort, usage,
  time, outcome) without spending model tokens on bookkeeping.
- Workflow rules are versioned so later changes can be judged by the log.

## Non-goals (for the base)

- Automatic model routing, head-to-head runs, rtk, periodic log reviews.
- Parallel workers, queues, dashboards.

## Anti-goals

- Lower quality to save cost. Every result passes the same gates regardless of
  model (user rule "perfect over cheap").
- Game data, secrets or game-derived output in the repo, the log, or a push.
- Touching the iOS work or the macOS baseline snapshot.

## Constraints

- One Mac; the user plays on it. Game runs, benchmarks and Metal tests are
  serialised by one lock and never run during builds. `pgrep -x
  MotorStormRecomp` before any game run; never kill a game the agent did not
  start.
- Codex sandbox has no Metal device.
- Codex and Claude hit usage limits; a run must record that outcome.

## Approaches considered

- A. Rules only: orchestrator calls CLIs itself and logs by hand. Rejected: log
  gaps and guessed token counts defeat the purpose.
- **B. Rules plus a small runner script. Chosen by the user.** The orchestrator
  decides; the script launches, locks, and records.
- C. Full scheduler with queue and dashboard. Rejected for now: one Mac,
  serial benchmarks, nothing measured yet. B can grow into it.

## Decided (by the user)

- Orchestrator = Antigravity; only it talks with the user, merges and pushes.
- Budget is set per task.
- Quality gates fixed for all models: tests, review by a different agent,
  fair A/B benchmark for perf work.
- One log record per run; every failure gets a cause; workflow rules versioned.
- Later: every N tasks a log review proposes routing/workflow changes, the
  user approves. Head-to-head runs only on small tasks.
- Sessions are reused when the next task is similar (same code area); before
  the new task the session is compressed.

## Design

### Files

- `WORKFLOW.md` (repo root, versioned with a `workflow_version` line): roles,
  gates, session policy, task-file and result-note templates, standing rules
  every executor prompt must carry.
- `tools/agents/run_task.py`: the runner. Plus a small self-test.
- Task files and result notes: `~/Developer/motorstorm-work/agent-tasks/<task-id>/`
  (local; may mention game internals).
- Log: `~/Developer/motorstorm-work/agent-log/runs.jsonl` (local, append-only).

### Runner

```
run_task.py --task <task-id> --agent codex|claude|agy --model M --effort E
            [--session new|reuse:<id>] [--worktree PATH] [--needs-lock]
```

1. Builds the prompt: standing rules + task file (+ previous result note when
   reusing a session).
2. On `reuse`, compresses the session with the CLI's built-in compaction
   (`/compact` sent headless to the resumed session) before the new task.
   Fallback only where a CLI cannot compact headless: ask the session for a
   summary note and start a new session from it. Each task still ends with a
   short result note (for the orchestrator and the log), independent of
   compaction.
3. Launches the CLI headless in the task's worktree:
   `claude -p --output-format json [--resume id]`,
   `codex exec --json [resume id]`,
   `agy -p --output-format json [--conversation id]`.
4. `--needs-lock` takes `~/Developer/motorstorm-work/agent-lock` (flock) for
   game/benchmark/Metal steps.
5. Parses usage, session id and exit status from the CLI's JSON; appends one
   record to `runs.jsonl`:
   `ts, workflow_version, task_id, step, task_type, agent, model, effort,
   session_id, session_mode, tokens_in, tokens_out, cost_if_reported,
   wall_s, exit, outcome, failure_cause`.
   `outcome` / `failure_cause` are filled by the orchestrator afterwards with
   `run_task.py --mark <run-id> kept|fixed|rejected|escalated|limit --cause "..."`.

### Session policy (base)

Reuse when the next task touches the same code area and the session is below
about half its context window and its last task did not fail. Otherwise new.
Always compress before reuse.

### Tools in every executor

graphify (navigation), ponytail (smallest change), caveman (agent-to-agent
chat; task files and result notes stay plain sentences). rtk: later trial.

## Left to the builder

- Exact JSON field names for usage in each CLI (verify by running each once).
- Lock implementation detail, record id format, self-test shape.
