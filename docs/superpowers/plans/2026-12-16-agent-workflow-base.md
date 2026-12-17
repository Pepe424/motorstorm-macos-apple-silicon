# Multi-agent workflow base: Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A runner that launches Codex/Claude/Antigravity executors headless with a chosen model and effort, reuses and compacts sessions, serialises game/benchmark runs, and logs one exact record per run; plus `WORKFLOW.md` with the rules.

**Architecture:** One stdlib-only Python script `tools/agents/run_task.py` with small pure functions (command building, usage parsing, record building) and a thin `main()` that runs them. The log is append-only JSONL; outcomes are added later as separate `mark` records, never by rewriting. Rules live in versioned `WORKFLOW.md`.

**Tech Stack:** Python 3 stdlib (`argparse`, `json`, `subprocess`, `fcntl`, `unittest`), CLIs `claude`, `codex`, `agy`.

**Spec:** `docs/superpowers/specs/2026-12-16-agent-workflow-design.md`

## Global Constraints

- Work in a new worktree: `git worktree add ~/Developer/motorstorm-worktrees/agents -b agents/base main` (main checkout has uncommitted iOS/user work; do not touch it).
- Stdlib only; no new dependencies.
- Local data paths: tasks `~/Developer/motorstorm-work/agent-tasks/<task-id>/`, log `~/Developer/motorstorm-work/agent-log/runs.jsonl`, lock `~/Developer/motorstorm-work/agent-lock`. Never inside the repo.
- The log never stores prompt text, task text, environment variables or CLI stdout; only the fields listed in Task 1.
- Fixtures committed to the repo are scrubbed: no home paths, account ids, emails, game-derived text.
- Executors never merge or push; only the orchestrator does.
- Do not push this branch; the orchestrator/user decides.

## Review Focus

1. CLI hits a usage limit or exits non-zero: a record is still written with `exit` set and `outcome` `"limit"` when the output says so; the runner exits with the CLI's code.
2. CLI output is not valid JSON or lacks usage fields: the record has `null` token fields, no crash.
3. Lock is held (game/bench running): runner waits, printing who holds it, up to `--lock-timeout` seconds (default 3600), then exits 75 without launching.
4. Two runners append at once: each record is one `write()` of one line on an `O_APPEND` file, so lines never interleave.
5. `--mark` for an unknown run id: exits 2 with a message, writes nothing.

---

### Task 1: Record, log and mark

**Files:**
- Create: `tools/agents/run_task.py`
- Test: `tools/agents/test_run_task.py`

**Interfaces:**
- Produces:
  - `WORKFLOW_VERSION_RE = r"^workflow_version:\s*(\S+)"` and `read_workflow_version(path: Path) -> str` (`"unknown"` if missing)
  - `build_record(*, task_id: str, step: str, task_type: str, agent: str, model: str, effort: str, session_id: str|None, session_mode: str, usage: dict, wall_s: float, exit: int, workflow_version: str) -> dict` — adds `run_id` (`"r-" + 12 hex`), `ts` (UTC ISO), `type: "run"`, `outcome: None`, `failure_cause: None`; `usage` keys copied: `tokens_in`, `tokens_out`, `cost`.
  - `append_record(log: Path, rec: dict) -> None` — creates parent dir, one `os.write` of `json.dumps(rec)+"\n"` to an `O_APPEND|O_CREAT` fd.
  - `mark(log: Path, run_id: str, outcome: str, cause: str|None) -> None` — `outcome in {"kept","fixed","rejected","escalated","limit"}`; raises `KeyError` if no `run` record has `run_id`; appends `{"type":"mark","run_id","outcome","failure_cause","ts"}`.

- [ ] **Step 1: Write failing tests** in `tools/agents/test_run_task.py` (`unittest`, temp dirs):
  - `test_build_record_fields`: record has exactly the keys `type, run_id, ts, workflow_version, task_id, step, task_type, agent, model, effort, session_id, session_mode, tokens_in, tokens_out, cost, wall_s, exit, outcome, failure_cause`; `run_id` matches `^r-[0-9a-f]{12}$`.
  - `test_append_is_one_line_each`: 50 appends from 4 threads give 200 lines, each `json.loads`-able.
  - `test_mark_appends_mark_record` and `test_mark_unknown_run_raises` (`KeyError`).
  - `test_mark_rejects_bad_outcome` (`ValueError`).
  - `test_workflow_version_missing` returns `"unknown"`.
- [ ] **Step 2: Run** `python3 -m unittest tools/agents/test_run_task.py -v` — expected FAIL (import error).
- [ ] **Step 3: Implement** the functions above in `tools/agents/run_task.py`.
- [ ] **Step 4: Run** the same command — expected all PASS.
- [ ] **Step 5: Commit** `git add tools/agents && git commit -m "agents: run log records and marks"`.

### Task 2: CLI commands and usage parsing

**Files:**
- Modify: `tools/agents/run_task.py`
- Test: `tools/agents/test_run_task.py`, fixtures `tools/agents/fixtures/{claude,codex,agy}.json[l]`

**Interfaces:**
- Consumes: nothing from Task 1.
- Produces:
  - `build_cmd(agent: str, model: str, effort: str, prompt: str, session_id: str|None, cwd: Path) -> list[str]`
  - `compact_cmd(agent: str, session_id: str) -> list[str]|None` — `None` means no headless compaction for that CLI.
  - `parse_output(agent: str, stdout: str) -> dict` with keys `session_id, tokens_in, tokens_out, cost, limit_hit` (missing → `None`/`False`, never raises).

- [ ] **Step 1: Capture real output once per CLI** (cheapest model, prompt `Reply with the single word OK.`, in a scratch dir), e.g.
  `claude -p "Reply with the single word OK." --output-format json --model haiku`
  `codex exec --json -m gpt-6.2-sol -c model_reasoning_effort=low "Reply with the single word OK."`
  `agy -p "Reply with the single word OK." --output-format json --model gemini-4-carbon-low`
  Then resume each by its session id with a second prompt, and try `/compact` headless on the resumed session. Record in a comment at the top of `run_task.py` the exact resume flag, effort flag, usage field paths and whether `/compact` worked, per CLI. Scrub and save outputs as fixtures. If a flag in this plan is wrong, use the one the CLI's `--help` shows.
- [ ] **Step 2: Write failing tests:** `test_parse_<agent>_fixture` asserts session id and integer token counts from each fixture; `test_parse_garbage` (`"not json"`) returns all `None` and `limit_hit False`; `test_parse_limit_message` (text containing the CLI's usage-limit message from its docs or a real occurrence) returns `limit_hit True`; `test_build_cmd_resume_<agent>` asserts the resume flag and session id are in the list; `test_compact_cmd` matches what Step 1 found.
- [ ] **Step 3: Run tests** — expected FAIL.
- [ ] **Step 4: Implement** the three functions.
- [ ] **Step 5: Run tests** — expected PASS.
- [ ] **Step 6: Commit** `git add tools/agents && git commit -m "agents: CLI commands and usage parsing"`.

### Task 3: Runner main (prompt, session reuse, lock, launch)

**Files:**
- Modify: `tools/agents/run_task.py`
- Test: `tools/agents/test_run_task.py`

**Interfaces:**
- Consumes: Task 1 and Task 2 functions.
- Produces CLI:
  ```
  run_task.py --task ID --step NAME --task-type TYPE --agent codex|claude|agy
              --model M --effort E [--session new|reuse:<id>] [--worktree PATH]
              [--needs-lock] [--lock-timeout SEC] [--workflow PATH]
  run_task.py --mark RUN_ID --outcome O [--cause TEXT]
  ```
  - `build_prompt(rules: str, task: str, prev_note: str|None) -> str` — rules, then task, then (if any) `Previous result note:` + note.
  - `agent_lock(path: Path, timeout: float)` — context manager over `fcntl.flock(LOCK_EX|LOCK_NB)` polled every 5 s; writes holder `pid task_id` into the file; raises `TimeoutError`.
  - Prompt inputs: standing rules = the `## Standing rules` section of `WORKFLOW.md`; task = `<tasks>/<task-id>/task.md`; prev note = `<tasks>/<task-id>/result.md` if it exists and session is `reuse`.
  - Flow: on `reuse:<id>` run `compact_cmd` first (if `None`, use the summary-note fallback: start `new` with the prev note); launch `build_cmd` with `cwd=--worktree`; measure wall time; `parse_output`; `append_record` with `outcome="limit"` mark when `limit_hit`; print `run_id`; exit with the CLI's code. Exit 75 on lock timeout, 2 on bad args/unknown run id.

- [ ] **Step 1: Write failing tests** using a fake CLI: put an executable `claude` shell script in a temp `PATH` dir that echoes the Task 2 claude fixture. Tests: `test_main_writes_one_record` (log has 1 `run` record, `agent=="claude"`, tokens from fixture); `test_main_reuse_runs_compact_first` (fake script logs its argv; first call is the compact command); `test_lock_timeout_exits_75` (hold the lock in-process, `--lock-timeout 1`); `test_mark_unknown_exits_2`; `test_log_has_no_prompt_text` (a unique marker string in `task.md` does not appear in `runs.jsonl`).
- [ ] **Step 2: Run tests** — expected FAIL.
- [ ] **Step 3: Implement** `build_prompt`, `agent_lock`, `main()`.
- [ ] **Step 4: Run** `python3 -m unittest tools/agents/test_run_task.py -v` — expected all PASS.
- [ ] **Step 5: Smoke test for real** with `--agent claude --model haiku --effort low` on a scratch task `smoke-001` whose `task.md` says `Reply OK.`; check one record in `runs.jsonl` with nonzero tokens; then `--mark <run_id> --outcome kept`.
- [ ] **Step 6: Commit** `git commit -am "agents: runner main with session reuse and lock"`.

### Task 4: WORKFLOW.md and doc links

**Files:**
- Create: `WORKFLOW.md`, `tools/agents/templates/task.md`, `tools/agents/templates/result.md`
- Modify: `AGENTS.md`: replace the "One AI session owns development..." paragraph with the orchestrator-ownership paragraph already written (uncommitted) in the main checkout's `AGENTS.md`, and add one line pointing to `WORKFLOW.md`

**Interfaces:**
- Consumes: runner CLI from Task 3; `read_workflow_version` reads `workflow_version: 1` from `WORKFLOW.md`.

- [ ] **Step 1: Write `WORKFLOW.md`** (plain sentences) with: first line `workflow_version: 1`; sections `## Roles` (orchestrator Antigravity: talks with user, merges, pushes; executors own their task branch only), `## Quality gates` (tests, review by a different agent in a separate session, fair interleaved A/B for perf; same for every model), `## Sessions` (spec's reuse rule; compact before reuse), `## Running a task` (runner command lines from Task 3, `--needs-lock` for game/bench/Metal steps, `--mark` after outcome with a failure cause for every non-`kept` outcome), `## Standing rules` (pgrep before game runs and never kill a game you did not start; no secrets, game files or game-derived data pushed; iOS work and the macOS baseline untouched; GitHub issue per finding; keep only A/B-proven perf changes; use graphify for navigation, ponytail for changes, caveman for chat; executors do not merge or push), `## Later (off in v1)` (log review every N tasks, head-to-head on small tasks only, rtk trial, routing table).
- [ ] **Step 2: Write templates:** `task.md` headings `Goal`, `Allowed files`, `Acceptance checks`, `Benchmark command`, `Budget`; `result.md` headings `What changed`, `Checks run and output`, `Numbers`, `Open issues`.
- [ ] **Step 3: Verify** `python3 -c "import sys; sys.path.insert(0,'tools/agents'); import run_task, pathlib; print(run_task.read_workflow_version(pathlib.Path('WORKFLOW.md')))"` prints `1`; the `## Standing rules` section is non-empty in a `build_prompt` call.
- [ ] **Step 4: Commit** `git add WORKFLOW.md tools/agents/templates AGENTS.md && git commit -m "agents: WORKFLOW.md v1 and templates"`.
