# Task <task-id>

## Goal

Describe the concrete outcome required and the scope boundary.

## Allowed files

- List exact files or directories this task may modify.

## Read-only paths and tools

List any extra read-only paths to pass with `--add-dir` and Claude permission specs to pass with `--allow-tools`.

## Rules from `runs.jsonl` failures

- If Claude `--allow-tools` is used: it denied chained Bash (`&&`, `;`, `|`, `cp -R`) in 12 logged permission-denial runs (`review_runs.py` count, explicit "denied"/"allow-tools" causes only). `Write` a standalone Python runner script and allow only `python3 <script>`.
- `--add-dir` grants read-only paths only. Add `--needs-lock` for any task that builds, runs the game, benchmarks, or runs Metal tests, even if it also reads extra paths.
- Use exact repo-relative or absolute paths for every file, worktree, and log; no "the usual" or globs in Allowed files.

Standing rule (not log-derived): never run `lldb`; record the command in `result.md` instead.

## Acceptance checks

- List exact test commands and assertions that must pass.

## Benchmark command

None (or exact `tools/perf/bench.sh` / A/B command and conditions).

## Budget

Model, effort, and maximum cost/turns allowed for this task.
