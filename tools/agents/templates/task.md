# Task <task-id>

## Goal

Describe the concrete outcome required and the scope boundary.

## Allowed files

- List exact files or directories this task may modify.

## Read-only paths and tools

List any extra read-only paths to pass with `--add-dir` and Claude permission specs to pass with `--allow-tools`.

## Rules proven by `runs.jsonl` failures

- Claude `--allow-tools` denies chained Bash (`&&`, `;`, `|`, `cp -R`). `Write` a standalone Python runner script, then allow only `python3 <script>`.
- Say whether the task is read-only or `--needs-lock` (builds, game runs, benchmarks, Metal tests); never mix both in one task.
- Use exact repo-relative or absolute paths for every file, worktree, and log; no "the usual" or globs in Allowed files.
- Never run `lldb`; record the command in `result.md` instead.

## Acceptance checks

- List exact test commands and assertions that must pass.

## Benchmark command

None (or exact `tools/perf/bench.sh` / A/B command and conditions).

## Budget

Model, effort, and maximum cost/turns allowed for this task.
