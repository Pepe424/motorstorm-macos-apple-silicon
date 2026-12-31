#!/usr/bin/env python3
"""Headless executor runner and append-only run log for MotorStorm workflows.

CLI probes verified 2026-12-16:
- claude (2.1.332):
  * new:    claude -p --output-format json --model <M> --effort <E> --permission-mode acceptEdits [--add-dir <dir>] -- <prompt>
  * resume: claude -p --output-format json --model <M> --effort <E> --permission-mode acceptEdits [--add-dir <dir>] --resume <id> -- <prompt>
  * compact: SUPPORTED headless:
    claude -p --output-format json --resume <id> /compact
    (returns {"subtype": "success", "local_command": "compact", "num_turns": 0})
  * output: single JSON object; session_id=.session_id,
    tokens_in=usage.input_tokens + usage.cache_creation_input_tokens + usage.cache_read_input_tokens,
    tokens_out=usage.output_tokens, cost=.total_cost_usd (cumulative across session).
- codex (codex-cli 0.177.4):
  * new:    codex exec --json -m <M> -c model_reasoning_effort=<E> -s workspace-write -C <cwd> [--add-dir <dir>] <prompt>
  * resume: codex exec resume --json -m <M> -c model_reasoning_effort=<E> <id> <prompt>
    (note: `codex exec resume` rejects -C/--cd, -s/--sandbox, and --add-dir; caller sets subprocess cwd)
  * --no-sandbox: new uses -s danger-full-access. The runner never resumes Codex; reuse starts a new session.
  * compact: NOT supported headless (sending "/compact" runs as a plain chat prompt).
    compact_cmd returns None; runner uses summary-note fallback.
  * output: JSONL events; session_id=thread.started.thread_id,
    tokens_in=turn.completed.usage.input_tokens (per-turn, includes cached_input_tokens),
    tokens_out=turn.completed.usage.output_tokens (per-turn), cost=None.
- agy (1.5.30):
  * new:    agy --output-format json --model <M> --effort <E> --mode auto [--add-dir <dir>] -p=<prompt>
  * resume: agy --output-format json --model <M> --effort <E> --mode auto [--add-dir <dir>] --conversation <id> -p=<prompt>
  * compact: SUPPORTED headless:
    agy --output-format json --conversation <id> -p=/compact
    (writes SYSTEM CHECKPOINT "# Resuming from a compaction" to session transcript)
  * output: single JSON object; session_id=.conversation_id,
    tokens_in=usage.input_tokens, tokens_out=usage.output_tokens (cumulative per conversation),
    cost=None.
"""

from __future__ import annotations

import argparse
import contextlib
import fcntl
import json
import math
import os
import re
import secrets
import signal
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Iterator

DEFAULT_WORK_ROOT = Path.home() / "Developer" / "motorstorm-work"
DEFAULT_TASKS_DIR = DEFAULT_WORK_ROOT / "agent-tasks"
DEFAULT_LOG_PATH = DEFAULT_WORK_ROOT / "agent-log" / "runs.jsonl"
DEFAULT_LOCK_PATH = DEFAULT_WORK_ROOT / "agent-lock"

WORKFLOW_VERSION_RE = r"^workflow_version:\s*(\S+)"
VALID_OUTCOMES = frozenset({"kept", "fixed", "rejected", "escalated", "limit"})
_LIMIT_TEXT_RE = re.compile(
    r"(?:usage\s+limit|rate\s+limit|rate_limit|hit\s+your\s+limit|out\s+of\s+extra\s+usage|"
    r"quota\s+exceeded|insufficient_quota|too\s+many\s+requests|credit\s+balance\s+is\s+too\s+low|"
    r"\b429\b)",
    re.IGNORECASE,
)


def _utc_now() -> str:
    """Return current UTC timestamp in ISO 8601 Z format."""
    return datetime.now(timezone.utc).isoformat().replace("+00:00", "Z")


def read_workflow_version(path: Path) -> str:
    """Read workflow_version from a WORKFLOW.md file, or return 'unknown'."""
    if not path.is_file():
        return "unknown"
    pattern = re.compile(WORKFLOW_VERSION_RE, re.MULTILINE)
    match = pattern.search(path.read_text(encoding="utf-8"))
    return match.group(1) if match else "unknown"


def build_record(
    *,
    task_id: str,
    step: str,
    task_type: str,
    agent: str,
    model: str,
    effort: str,
    session_id: str | None,
    session_mode: str,
    usage: dict[str, Any],
    wall_s: float,
    exit: int,
    workflow_version: str,
) -> dict[str, Any]:
    """Build a single append-only run log record without prompt or stdout content."""
    return {
        "type": "run",
        "run_id": f"r-{secrets.token_hex(6)}",
        "ts": _utc_now(),
        "workflow_version": workflow_version,
        "task_id": task_id,
        "step": step,
        "task_type": task_type,
        "agent": agent,
        "model": model,
        "effort": effort,
        "session_id": session_id,
        "session_mode": session_mode,
        "tokens_in": usage.get("tokens_in"),
        "tokens_out": usage.get("tokens_out"),
        "cost": usage.get("cost"),
        "wall_s": round(wall_s, 3),
        "exit": exit,
        "outcome": None,
        "failure_cause": None,
    }


def append_record(log: Path, rec: dict[str, Any]) -> None:
    """Append one JSON record atomically as a single line using O_APPEND."""
    log.parent.mkdir(parents=True, exist_ok=True)
    payload = (json.dumps(rec, separators=(",", ":")) + "\n").encode("utf-8")
    fd = os.open(str(log), os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o644)
    try:
        written = os.write(fd, payload)
        if written != len(payload):
            raise OSError(f"short write to {log}: {written}/{len(payload)} bytes")
    finally:
        os.close(fd)


def mark(log: Path, run_id: str, outcome: str, cause: str | None = None) -> None:
    """Append a mark record for an existing run_id."""
    if outcome not in VALID_OUTCOMES:
        raise ValueError(f"invalid outcome {outcome!r}; expected one of {sorted(VALID_OUTCOMES)}")
    if outcome != "kept" and not (cause and cause.strip()):
        raise ValueError(f"outcome {outcome!r} requires a non-empty cause")
    if not log.is_file():
        raise KeyError(f"unknown run_id {run_id!r}: log {log} does not exist")

    found = False
    with log.open("r", encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if not line:
                continue
            try:
                rec = json.loads(line)
            except json.JSONDecodeError:
                continue
            if rec.get("type") == "run" and rec.get("run_id") == run_id:
                found = True
                break

    if not found:
        raise KeyError(f"unknown run_id {run_id!r}")

    append_record(
        log,
        {
            "type": "mark",
            "run_id": run_id,
            "outcome": outcome,
            "failure_cause": cause,
            "ts": _utc_now(),
        },
    )


def _as_int(val: Any) -> int | None:
    if isinstance(val, bool) or not isinstance(val, (int, float)):
        return None
    return int(val)


def _as_float(val: Any) -> float | None:
    if isinstance(val, bool) or not isinstance(val, (int, float)):
        return None
    return float(val)


def _is_limit_text(val: Any) -> bool:
    return isinstance(val, str) and bool(_LIMIT_TEXT_RE.search(val))


def _empty_parsed(limit_hit: bool = False) -> dict[str, Any]:
    return {
        "session_id": None,
        "tokens_in": None,
        "tokens_out": None,
        "cost": None,
        "limit_hit": limit_hit,
    }


def _load_single_json(stdout: str) -> dict[str, Any] | None:
    text = stdout.strip()
    if not text:
        return None
    for candidate in (text, text.splitlines()[-1].strip()):
        try:
            obj = json.loads(candidate)
        except json.JSONDecodeError:
            continue
        if isinstance(obj, dict):
            return obj
        if isinstance(obj, list):
            for item in reversed(obj):
                if isinstance(item, dict) and item.get("type") == "result":
                    return item
            for item in reversed(obj):
                if isinstance(item, dict):
                    return item
    return None


def build_cmd(
    agent: str,
    model: str,
    effort: str,
    prompt: str,
    session_id: str | None,
    cwd: Path,
    task_dir: Path | None = None,
    *,
    add_dirs: list[str] | None = None,
    allow_tools: list[str] | None = None,
    no_sandbox: bool = False,
) -> list[str]:
    """Build headless CLI command args for claude, codex, or agy."""
    if allow_tools and agent != "claude":
        raise ValueError(f"--allow-tools is not supported by {agent}")
    if no_sandbox and agent != "codex":
        raise ValueError(f"--no-sandbox is not supported by {agent}")
    if add_dirs and agent == "codex" and session_id:
        raise ValueError("--add-dir is not supported by codex exec resume")
    if no_sandbox and session_id:
        raise ValueError("--no-sandbox is not supported by codex exec resume")
    directories = [str(task_dir)] if task_dir is not None else []
    directories.extend(add_dirs or [])

    if agent == "claude":
        cmd = [
            "claude",
            "-p",
            "--output-format",
            "json",
            "--model",
            model,
            "--effort",
            effort,
            "--permission-mode",
            "acceptEdits",
        ]
        if directories:
            cmd.extend(["--add-dir", *directories])
        if allow_tools:
            cmd.extend(["--allowedTools", *allow_tools])
        if session_id:
            cmd.extend(["--resume", session_id])
        cmd.extend(["--", prompt])
        return cmd

    if agent == "codex":
        if session_id:
            return [
                "codex",
                "exec",
                "resume",
                "--json",
                "-m",
                model,
                "-c",
                f"model_reasoning_effort={effort}",
                session_id,
                prompt,
            ]
        cmd = [
            "codex",
            "exec",
            "--json",
            "-m",
            model,
            "-c",
            f"model_reasoning_effort={effort}",
            "-s",
            "danger-full-access" if no_sandbox else "workspace-write",
            "-C",
            str(cwd),
        ]
        for directory in directories:
            cmd.extend(["--add-dir", directory])
        cmd.append(prompt)
        return cmd

    if agent == "agy":
        cmd = [
            "agy",
            "--output-format",
            "json",
            "--model",
            model,
            "--effort",
            effort,
            "--mode",
            "auto",
        ]
        for directory in directories:
            cmd.extend(["--add-dir", directory])
        if session_id:
            cmd.extend(["--conversation", session_id])
        cmd.append(f"-p={prompt}")
        return cmd

    raise ValueError(f"unsupported agent {agent!r}")


def compact_cmd(agent: str, session_id: str) -> list[str] | None:
    """Return headless context compaction command for a session, or None if unsupported."""
    if agent == "claude":
        return ["claude", "-p", "--output-format", "json", "--resume", session_id, "/compact"]
    if agent == "codex":
        return None
    if agent == "agy":
        return ["agy", "--output-format", "json", "--conversation", session_id, "-p=/compact"]
    raise ValueError(f"unsupported agent {agent!r}")


def _parse_claude(stdout: str) -> dict[str, Any]:
    obj = _load_single_json(stdout)
    if obj is None:
        return _empty_parsed(_is_limit_text(stdout))

    usage = obj.get("usage")
    tokens_in = None
    tokens_out = None
    if isinstance(usage, dict):
        in_parts = [
            _as_int(usage.get(k))
            for k in ("input_tokens", "cache_creation_input_tokens", "cache_read_input_tokens")
        ]
        if any(v is not None for v in in_parts):
            tokens_in = sum(v for v in in_parts if v is not None)
        tokens_out = _as_int(usage.get("output_tokens"))

    limit_hit = False
    if obj.get("is_error") or (obj.get("subtype") and obj.get("subtype") != "success"):
        if obj.get("api_error_status") == 429 or any(
            _is_limit_text(obj.get(k)) for k in ("result", "error", "message", "subtype")
        ):
            limit_hit = True

    return {
        "session_id": obj.get("session_id") if isinstance(obj.get("session_id"), str) else None,
        "tokens_in": tokens_in,
        "tokens_out": tokens_out,
        "cost": _as_float(obj.get("total_cost_usd")),
        "limit_hit": limit_hit,
    }


def _parse_codex(stdout: str) -> dict[str, Any]:
    session_id: str | None = None
    tokens_in: int | None = None
    tokens_out: int | None = None
    limit_hit = False
    completed = False
    saw_json = False

    for line in stdout.splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            obj = json.loads(line)
        except json.JSONDecodeError:
            continue
        if not isinstance(obj, dict):
            continue
        saw_json = True
        ev_type = obj.get("type")
        if ev_type == "thread.started" and isinstance(obj.get("thread_id"), str):
            session_id = obj["thread_id"]
        elif ev_type == "turn.completed":
            completed = True
            if isinstance(obj.get("usage"), dict):
                u = obj["usage"]
                u_in = _as_int(u.get("input_tokens"))
                u_out = _as_int(u.get("output_tokens"))
                if u_in is not None:
                    tokens_in = (tokens_in or 0) + u_in
                if u_out is not None:
                    tokens_out = (tokens_out or 0) + u_out
        elif ev_type == "error":
            if _is_limit_text(obj.get("message")):
                limit_hit = True
        elif ev_type == "turn.failed":
            err = obj.get("error")
            msg = err.get("message") if isinstance(err, dict) else err
            if _is_limit_text(msg):
                limit_hit = True

    if not saw_json:
        return _empty_parsed(_is_limit_text(stdout))

    return {
        "session_id": session_id,
        "tokens_in": tokens_in,
        "tokens_out": tokens_out,
        "cost": None,
        "limit_hit": limit_hit and not completed,
    }


def _parse_agy(stdout: str) -> dict[str, Any]:
    obj = _load_single_json(stdout)
    if obj is None:
        return _empty_parsed(_is_limit_text(stdout))

    usage = obj.get("usage")
    tokens_in = _as_int(usage.get("input_tokens")) if isinstance(usage, dict) else None
    tokens_out = _as_int(usage.get("output_tokens")) if isinstance(usage, dict) else None

    limit_hit = False
    status = obj.get("status")
    if status != "SUCCESS" or obj.get("error"):
        if any(_is_limit_text(obj.get(k)) for k in ("error", "message", "response", "status")):
            limit_hit = True

    conv_id = obj.get("conversation_id")
    return {
        "session_id": conv_id if isinstance(conv_id, str) else None,
        "tokens_in": tokens_in,
        "tokens_out": tokens_out,
        "cost": None,
        "limit_hit": limit_hit,
    }


def parse_output(agent: str, stdout: str) -> dict[str, Any]:
    """Extract session_id, token usage, cost, and limit_hit from CLI stdout."""
    if not isinstance(stdout, str):
        return _empty_parsed()
    if agent == "claude":
        return _parse_claude(stdout)
    if agent == "codex":
        return _parse_codex(stdout)
    if agent == "agy":
        return _parse_agy(stdout)
    return _empty_parsed(_is_limit_text(stdout))


def extract_standing_rules(text: str) -> str:
    """Extract the '## Standing rules' section body from WORKFLOW.md text."""
    lines = text.splitlines()
    in_section = False
    collected: list[str] = []
    for line in lines:
        stripped = line.strip()
        if not in_section:
            if stripped.lower() == "## standing rules":
                in_section = True
            continue
        if line.startswith("## "):
            break
        collected.append(line)
    return "\n".join(collected).strip()


def read_standing_rules(path: Path) -> str:
    """Read '## Standing rules' from path if present, else empty string."""
    if not path.is_file():
        return ""
    return extract_standing_rules(path.read_text(encoding="utf-8"))


def build_prompt(
    rules: str,
    task: str,
    prev_note: str | None,
    result_path: Path | None = None,
) -> str:
    """Assemble executor prompt from standing rules, task text, and optional prior note."""
    parts: list[str] = []
    if rules.strip():
        parts.append(f"Standing rules:\n{rules.strip()}")
    parts.append(task.strip())
    if prev_note is not None and prev_note.strip():
        parts.append(f"Previous result note:\n{prev_note.strip()}")
    if result_path is not None:
        parts.append(f"Write your result note to {result_path}.")
    return "\n\n".join(parts)


@contextlib.contextmanager
def agent_lock(path: Path, timeout: float, holder: str = "") -> Iterator[None]:
    """Acquire an exclusive flock on path, polling every 5 s up to timeout seconds."""
    path.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(str(path), os.O_RDWR | os.O_CREAT, 0o644)
    acquired = False
    deadline = time.monotonic() + max(0.0, timeout)
    try:
        while True:
            try:
                fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                acquired = True
                break
            except BlockingIOError:
                os.lseek(fd, 0, os.SEEK_SET)
                owner = os.read(fd, 512).decode("utf-8", errors="replace").strip() or "unknown"
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    sys.stderr.write(f"Agent lock timeout after {timeout}s; held by: {owner}\n")
                    raise TimeoutError(f"lock {path} held by: {owner}")
                sys.stderr.write(f"Waiting for agent lock ({path}); held by: {owner}\n")
                time.sleep(min(5.0, remaining))

        os.ftruncate(fd, 0)
        os.lseek(fd, 0, os.SEEK_SET)
        os.write(fd, f"{os.getpid()} {holder}\n".strip().encode("utf-8") + b"\n")
        yield
    finally:
        if acquired:
            try:
                os.ftruncate(fd, 0)
            except OSError:
                pass
            fcntl.flock(fd, fcntl.LOCK_UN)
        os.close(fd)


def _resolve_workflow_path(workflow_arg: str | None, _worktree: Path) -> Path:
    if workflow_arg:
        return Path(workflow_arg)
    return Path(__file__).resolve().parents[2] / "WORKFLOW.md"


def _parse_session_arg(session_arg: str) -> tuple[str, str | None]:
    if session_arg == "new":
        return ("new", None)
    if session_arg.startswith("reuse:") and len(session_arg) > len("reuse:"):
        return ("reuse", session_arg[len("reuse:") :])
    raise ValueError(f"invalid --session {session_arg!r}; expected 'new' or 'reuse:<id>'")


def _iter_run_records(log: Path) -> Iterator[dict[str, Any]]:
    if not log.is_file():
        return
    with log.open("r", encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if not line:
                continue
            try:
                rec = json.loads(line)
            except json.JSONDecodeError:
                continue
            if isinstance(rec, dict) and rec.get("type") == "run":
                yield rec


def _find_last_run_for_session(log: Path, session_id: str) -> dict[str, Any] | None:
    last: dict[str, Any] | None = None
    for rec in _iter_run_records(log):
        if rec.get("session_id") == session_id:
            last = rec
    return last


def _session_logged_totals(log: Path, session_id: str) -> tuple[int, int, float]:
    total_in = 0
    total_out = 0
    total_cost = 0.0
    for rec in _iter_run_records(log):
        if rec.get("session_id") != session_id:
            continue
        if isinstance(rec.get("tokens_in"), int):
            total_in += rec["tokens_in"]
        if isinstance(rec.get("tokens_out"), int):
            total_out += rec["tokens_out"]
        if isinstance(rec.get("cost"), (int, float)):
            total_cost += float(rec["cost"])
    return total_in, total_out, total_cost


def _adjust_cumulative_usage(
    agent: str,
    parsed: dict[str, Any],
    log: Path,
    resume_id: str | None,
) -> dict[str, Any]:
    if not resume_id:
        return parsed
    prior_in, prior_out, prior_cost = _session_logged_totals(log, resume_id)
    adjusted = dict(parsed)
    if agent == "claude" and isinstance(adjusted.get("cost"), (int, float)):
        adjusted["cost"] = round(max(0.0, float(adjusted["cost"]) - prior_cost), 10)
    elif agent == "agy":
        if isinstance(adjusted.get("tokens_in"), int):
            adjusted["tokens_in"] = max(0, adjusted["tokens_in"] - prior_in)
        if isinstance(adjusted.get("tokens_out"), int):
            adjusted["tokens_out"] = max(0, adjusted["tokens_out"] - prior_out)
    return adjusted


def _decode_stream(data: str | bytes | None) -> str:
    if data is None:
        return ""
    if isinstance(data, bytes):
        return data.decode("utf-8", errors="replace")
    return data


def _normalize_exit(rc: int) -> int:
    return 128 - rc if rc < 0 else rc


def devtools_security_enabled() -> bool:
    """Return True if non-Darwin or macOS Developer Mode is enabled without password prompts."""
    if sys.platform != "darwin":
        return True
    try:
        proc = subprocess.run(["DevToolsSecurity", "-status"], capture_output=True, text=True, timeout=2)
    except (OSError, subprocess.SubprocessError):
        return False
    return proc.returncode == 0 and "enabled" in (proc.stdout or "").lower()


@contextlib.contextmanager
def _headless_lldb_guard(base_env: dict[str, str] | None = None) -> Iterator[dict[str, str] | None]:
    """Shadow lldb on macOS when Developer Mode is disabled so headless executors fail fast."""
    if sys.platform != "darwin" or os.environ.get("RUN_TASK_DISABLE_LLDB_GUARD") == "1" or devtools_security_enabled():
        yield base_env
        return
    with tempfile.TemporaryDirectory(prefix="run-task-lldb-guard-") as guard_dir:
        shim = Path(guard_dir) / "lldb"
        shim.write_text(
            "#!/bin/sh\n"
            'echo "BLOCKED: lldb requires macOS Developer Tools password authentication and cannot run unattended in a headless executor. Record the needed command in result.md so the orchestrator notifies the user first." >&2\n'
            "exit 126\n",
            encoding="utf-8",
        )
        shim.chmod(0o755)
        env = dict(os.environ if base_env is None else base_env)
        cur_path = env.get("PATH", "")
        env["PATH"] = f"{guard_dir}{os.pathsep}{cur_path}" if cur_path else guard_dir
        yield env


STALL_TIMEOUT_S = 900.0
# The hung runs in #292 used under 0.04 s per 15 minutes; working agents use seconds per minute.
STALL_MIN_CPU_S = 0.1
SAMPLE_S = 10.0
RUN_MARK = "RUN_TASK_MARK"


def _seconds_arg(value: str) -> float:
    seconds = float(value)
    if not math.isfinite(seconds) or seconds < 0:
        raise argparse.ArgumentTypeError("must be a finite number of seconds, 0 or more")
    return seconds


def _cpu_seconds(value: str) -> float:
    days, _, clock = value.rpartition("-")
    total = 0.0
    for part in clock.split(":"):
        total = total * 60 + float(part)
    return total + 86400 * int(days or 0)


class _ProcessTree:
    """The agent and its descendants, including ones that detached.

    A detached process is found if it was seen under its parent, or by the run's mark in its
    environment. macOS hides the environment of its own binaries (/bin/sleep), so one of those
    that detaches between two samples is missed.
    """

    def __init__(self, root: int, mark: str = "") -> None:
        self.root = root
        self.mark = mark
        self.started: dict[int, str] = {}  # pid -> start time, so a reused pid is not ours

    def sample(self) -> dict[int, float] | None:
        """CPU seconds by live pid, or None if ps gave no answer."""
        try:
            out = subprocess.check_output(
                ["ps", "-Eww", "-axo", "pid=,ppid=,time=,stat=,lstart=,command="],
                encoding="utf-8", errors="replace", timeout=5, stdin=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env={**os.environ, "LC_ALL": "C"},
            )
        except (OSError, subprocess.SubprocessError):
            return None
        rows: dict[int, tuple[float, str]] = {}
        children: dict[int, list[int]] = {}
        marked: list[int] = []
        for line in out.split("\n"):
            try:
                pid, ppid, used, stat, *start, command = line.split(None, 9)
                row = (_cpu_seconds(used), " ".join(start))
                pid, ppid = int(pid), int(ppid)
            except ValueError:
                continue
            if stat.startswith("Z"):
                continue
            rows[pid] = row
            children.setdefault(ppid, []).append(pid)
            if self.mark and f"{RUN_MARK}={self.mark}" in command:
                marked.append(pid)
        if not rows:
            return None
        if not self.started and self.root in rows:
            self.started[self.root] = rows[self.root][1]
        live: dict[int, float] = {}
        todo = marked + [pid for pid, start in self.started.items() if pid in rows and rows[pid][1] == start]
        while todo:
            pid = todo.pop()
            if pid not in live:
                live[pid], self.started[pid] = rows[pid]
                todo.extend(children.get(pid, []))
        return live

    def kill(self) -> None:
        # Stop everything before killing anything: a running process can start another one, and
        # a child whose parent died first is no longer found through that parent (#328).
        stopped: set[int] = set()
        quiet = 0
        for _ in range(8):
            live = self.sample()
            # A stopped process cannot leave, so a listing without it is incomplete (#335, #336).
            if live is None or not stopped <= live.keys():
                time.sleep(0.5)
                continue
            new = live.keys() - stopped
            # Two listings without a new process, because one can miss a row (#343).
            quiet = 0 if new else quiet + 1
            if quiet == 2:
                break
            for pid in new:
                # Record only a delivered stop: then the pid cannot be reused before the kill (#334).
                with contextlib.suppress(OSError):
                    os.kill(pid, signal.SIGSTOP)
                    stopped.add(pid)
        for pid in stopped:
            with contextlib.suppress(OSError):
                os.kill(pid, signal.SIGKILL)
        # Give them time to exit, because the caller releases the hardware lock next.
        for _ in range(5 if stopped else 0):
            live = self.sample()
            if live is not None and not live:
                return
            time.sleep(0.2)


def _execute_cli(
    cmd: list[str],
    cwd: Path,
    timeout: float | None = None,
    stall_timeout: float = STALL_TIMEOUT_S,
    kill_leftovers: bool = False,
) -> tuple[int, str, str, float]:
    """Run the agent. Exit 124 = --max-wall reached, 125 = stalled; both kill its process tree.

    kill_leftovers also ends children that outlive a finished agent, so that none
    still uses the hardware after the lock is released.
    """
    t0 = time.monotonic()
    # Files, not pipes: a leftover child that holds a pipe open would block the runner.
    with tempfile.TemporaryFile() as out, tempfile.TemporaryFile() as err:
        try:
            with _headless_lldb_guard() as exec_env:
                mark = secrets.token_hex(16)
                exec_env = {**(os.environ if exec_env is None else exec_env), RUN_MARK: mark}
                # stdin must be closed: `codex exec` waits for its end before the first turn (#292).
                proc = subprocess.Popen(
                    cmd, cwd=str(cwd), env=exec_env, stdin=subprocess.DEVNULL, stdout=out, stderr=err
                )
                tree = _ProcessTree(proc.pid, mark)
                finished = False
                try:
                    rc, message = _watch_cli(proc, tree, (out, err), t0, timeout, stall_timeout)
                    finished = rc == proc.returncode
                finally:
                    try:
                        if not finished:
                            # Stop, not kill: its children must stay attached until they are listed.
                            proc.send_signal(signal.SIGSTOP)
                        if not finished or kill_leftovers:
                            tree.kill()
                    finally:
                        if not finished:
                            proc.kill()
                    if not finished:
                        # A process stuck in the kernel can outlive SIGKILL; do not wait for it.
                        with contextlib.suppress(subprocess.TimeoutExpired):
                            proc.wait(timeout=10)
        except OSError as exc:
            return (127, "", f"{exc}\n", time.monotonic() - t0)
        texts = []
        for stream in (out, err):
            # pread, because a leftover child shares this file's position and can still write.
            fd = stream.fileno()
            texts.append(_decode_stream(os.pread(fd, os.fstat(fd).st_size, 0)))
    return (_normalize_exit(rc), texts[0], texts[1] + message, time.monotonic() - t0)


def _watch_cli(
    proc: subprocess.Popen,
    tree: _ProcessTree,
    streams: tuple[Any, Any],
    t0: float,
    timeout: float | None,
    stall_timeout: float,
) -> tuple[int, str]:
    active_at = t0
    seen: dict[int, float] = {}
    written = 0
    while True:
        live = tree.sample()
        size = sum(os.fstat(stream.fileno()).st_size for stream in streams)
        now = time.monotonic()
        # If ps gives no answer, only new output counts as activity.
        if size != written or (
            live is not None
            and (live.keys() != seen.keys() or sum(live.values()) - sum(seen.values()) >= STALL_MIN_CPU_S)
        ):
            active_at, written = now, size
            seen = seen if live is None else live
        ends = [now + SAMPLE_S]
        if stall_timeout > 0:
            ends.append(active_at + stall_timeout)
        if timeout is not None:
            ends.append(t0 + timeout)
        with contextlib.suppress(subprocess.TimeoutExpired):
            return proc.wait(timeout=max(0.05, min(ends) - now)), ""
        if timeout is not None and time.monotonic() >= t0 + timeout:
            return 124, f"Command timed out after {timeout}s\n"
        if stall_timeout > 0 and now >= active_at + stall_timeout:
            return 125, f"STALLED: no output, CPU use or process change for {stall_timeout:g}s; killed\n"


def _record_cli_run(
    *,
    log_path: Path,
    task_dir: Path,
    task_id: str,
    step: str,
    task_type: str,
    agent: str,
    model: str,
    effort: str,
    session_mode: str,
    fallback_session_id: str | None,
    delta_session_id: str | None,
    rc: int,
    stdout: str,
    stderr: str,
    wall_s: float,
    workflow_version: str,
) -> tuple[dict[str, Any], bool]:
    parsed = parse_output(agent, stdout)
    if rc != 0 and not parsed["limit_hit"] and _is_limit_text(stderr):
        parsed["limit_hit"] = True
    adjusted = _adjust_cumulative_usage(agent, parsed, log_path, delta_session_id)
    rec = build_record(
        task_id=task_id,
        step=step,
        task_type=task_type,
        agent=agent,
        model=model,
        effort=effort,
        session_id=parsed["session_id"] or fallback_session_id,
        session_mode=session_mode,
        usage=adjusted,
        wall_s=wall_s,
        exit=rc,
        workflow_version=workflow_version,
    )
    append_record(log_path, rec)
    if stdout:
        task_dir.mkdir(parents=True, exist_ok=True)
        (task_dir / f"{rec['run_id']}.out").write_text(stdout, encoding="utf-8")
    if parsed["limit_hit"]:
        mark(log_path, rec["run_id"], "limit", "usage limit")
    return rec, bool(parsed["limit_hit"])


def _build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Run a headless agent task, mark a run, or log orchestrator usage.")
    parser.add_argument("--task", help="Task ID under tasks directory")
    parser.add_argument("--step", help="Step name")
    parser.add_argument("--task-type", help="Task category (e.g. code, review, bench)")
    parser.add_argument("--agent", choices=("codex", "claude", "agy"), help="Executor CLI")
    parser.add_argument("--model", help="Executor or orchestrator model name")
    parser.add_argument("--effort", help="Effort level (e.g. low, medium, high)")
    parser.add_argument("--session", default="new", help="Session mode: new or reuse:<id>")
    parser.add_argument("--worktree", default=".", help="Working directory for the executor")
    parser.add_argument("--add-dir", action="append", help="Extra workspace directory (repeatable)")
    parser.add_argument("--allow-tools", action="append", help="Claude tool permission spec (repeatable)")
    parser.add_argument("--no-sandbox", action="store_true", help="Run Codex without its sandbox (Metal, ps, shared .git)")
    parser.add_argument("--needs-lock", action="store_true", help="Acquire global agent lock")
    parser.add_argument("--lock-timeout", type=float, default=3600.0, help="Lock wait timeout in s")
    parser.add_argument("--max-wall", type=_seconds_arg, default=None, help="CLI timeout in seconds")
    parser.add_argument(
        "--stall-timeout", type=_seconds_arg, default=STALL_TIMEOUT_S,
        help="Kill the agent (exit 125) after this many seconds without activity; 0 disables",
    )
    parser.add_argument("--workflow", help="Path to WORKFLOW.md")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--mark", help="Mark an existing run_id with an outcome")
    mode.add_argument("--orchestrator-usage", action="store_true", help="Append an orchestrator usage record")
    parser.add_argument("--tokens-in", type=int, help="Orchestrator input token count")
    parser.add_argument("--tokens-out", type=int, help="Orchestrator output token count")
    parser.add_argument("--note", help="Optional orchestrator usage note")
    parser.add_argument("--outcome", help="Outcome for --mark")
    parser.add_argument("--cause", help="Failure cause for --mark")
    parser.add_argument("--tasks-dir", default=str(DEFAULT_TASKS_DIR), help="Override tasks directory")
    parser.add_argument("--log", default=str(DEFAULT_LOG_PATH), help="Override runs.jsonl path")
    parser.add_argument("--lock-file", default=str(DEFAULT_LOCK_PATH), help="Override lock file path")
    return parser


def _handle_mark(args: argparse.Namespace, log_path: Path) -> int:
    if not args.outcome:
        sys.stderr.write("--mark requires --outcome\n")
        return 2
    try:
        mark(log_path, args.mark, args.outcome, args.cause)
    except (KeyError, ValueError) as exc:
        sys.stderr.write(f"Error: {exc}\n")
        return 2
    return 0


def _handle_orchestrator_usage(args: argparse.Namespace, log_path: Path) -> int:
    if not args.task or not args.task.strip():
        sys.stderr.write("--orchestrator-usage requires --task\n")
        return 2
    for flag, count in (("--tokens-in", args.tokens_in), ("--tokens-out", args.tokens_out)):
        if count is None or count < 0:
            sys.stderr.write(f"--orchestrator-usage requires {flag} as a non-negative integer\n")
            return 2
    workflow_path = _resolve_workflow_path(args.workflow, Path(args.worktree))
    append_record(log_path, {
        "type": "orchestrator_usage",
        "ts": _utc_now(),
        "workflow_version": read_workflow_version(workflow_path),
        "task_id": args.task,
        "role": "orchestrator",
        "model": args.model,
        "tokens_in": args.tokens_in,
        "tokens_out": args.tokens_out,
        "note": args.note,
    })
    return 0


def main(argv: list[str] | None = None) -> int:
    """CLI entrypoint for executor runs, marks, and orchestrator usage."""
    parser = _build_arg_parser()
    try:
        args = parser.parse_args(argv)
    except SystemExit as exc:
        return exc.code if isinstance(exc.code, int) else 2

    log_path = Path(args.log)
    if args.mark is not None or args.orchestrator_usage:
        for flag, values in (("--add-dir", args.add_dir), ("--allow-tools", args.allow_tools), ("--no-sandbox", args.no_sandbox)):
            if values:
                sys.stderr.write(f"{flag} is only supported for executor runs\n")
                return 2
    if args.mark is not None:
        return _handle_mark(args, log_path)
    if args.orchestrator_usage:
        return _handle_orchestrator_usage(args, log_path)

    missing = [
        flag
        for flag, val in (
            ("--task", args.task),
            ("--step", args.step),
            ("--task-type", args.task_type),
            ("--agent", args.agent),
            ("--model", args.model),
            ("--effort", args.effort),
        )
        if not val
    ]
    if missing:
        sys.stderr.write(f"Missing required arguments: {', '.join(missing)}\n")
        return 2
    if args.allow_tools and args.agent != "claude":
        sys.stderr.write(f"--allow-tools is not supported by {args.agent}\n")
        return 2
    if args.no_sandbox and args.agent != "codex":
        sys.stderr.write(f"--no-sandbox is not supported by {args.agent}\n")
        return 2

    try:
        session_mode, resume_id = _parse_session_arg(args.session)
    except ValueError as exc:
        sys.stderr.write(f"Error: {exc}\n")
        return 2

    worktree = Path(args.worktree).resolve()
    if not worktree.is_dir():
        sys.stderr.write(f"Worktree directory not found: {worktree}\n")
        return 2

    add_dirs = [Path(d).expanduser().resolve() for d in args.add_dir or []]
    for directory in add_dirs:
        if not directory.is_dir():
            sys.stderr.write(f"--add-dir directory not found: {directory}\n")
            return 2

    tasks_dir = Path(args.tasks_dir)
    task_dir = (tasks_dir / args.task).resolve()
    task_file = task_dir / "task.md"
    if not task_file.is_file():
        sys.stderr.write(f"Task file not found: {task_file}\n")
        return 2

    task_text = task_file.read_text(encoding="utf-8")
    prev_note: str | None = None
    if session_mode == "reuse" and resume_id:
        prior = _find_last_run_for_session(log_path, resume_id)
        candidate_files = []
        if prior and isinstance(prior.get("task_id"), str):
            candidate_files.append(tasks_dir / prior["task_id"] / "result.md")
        candidate_files.append(task_dir / "result.md")
        for result_file in candidate_files:
            if result_file.is_file():
                prev_note = result_file.read_text(encoding="utf-8")
                break

    workflow_path = _resolve_workflow_path(args.workflow, worktree)
    workflow_version = read_workflow_version(workflow_path)
    standing_rules = read_standing_rules(workflow_path)

    lock_ctx: contextlib.AbstractContextManager[Any] = (
        agent_lock(Path(args.lock_file), args.lock_timeout, holder=f"{args.task} {args.step}")
        if args.needs_lock
        else contextlib.nullcontext()
    )

    effective_mode = session_mode
    try:
        with lock_ctx:
            actual_resume_id = resume_id
            if session_mode == "reuse" and resume_id:
                comp = compact_cmd(args.agent, resume_id)
                if comp is None:
                    if not (prev_note and prev_note.strip()):
                        sys.stderr.write("Session reuse fallback requires a non-empty prior result.md note\n")
                        return 2
                    actual_resume_id = None
                    effective_mode = "reuse-fallback"
                else:
                    c_rc, c_out, c_err, c_wall = _execute_cli(comp, worktree, timeout=args.max_wall, stall_timeout=args.stall_timeout, kill_leftovers=args.needs_lock)
                    c_rec, c_limit = _record_cli_run(
                        log_path=log_path,
                        task_dir=task_dir,
                        task_id=args.task,
                        step=f"{args.step}:compact",
                        task_type=args.task_type,
                        agent=args.agent,
                        model=args.model,
                        effort=args.effort,
                        session_mode="reuse",
                        fallback_session_id=resume_id,
                        delta_session_id=resume_id,
                        rc=c_rc,
                        stdout=c_out,
                        stderr=c_err,
                        wall_s=c_wall,
                        workflow_version=workflow_version,
                    )
                    if c_limit:
                        print(c_rec["run_id"])
                        return c_rc
                    if c_rc != 0:
                        if not (prev_note and prev_note.strip()):
                            sys.stderr.write(
                                f"Compaction failed (exit {c_rc}) and no prior result.md note exists for fallback\n"
                            )
                            return 2
                        sys.stderr.write(
                            f"Compaction failed (exit {c_rc}); falling back to new session with summary note\n"
                        )
                        actual_resume_id = None
                        effective_mode = "reuse-fallback"

            result_path = (task_dir / "result.md").resolve()
            prompt = build_prompt(standing_rules, task_text, prev_note, result_path=result_path)
            cmd = build_cmd(
                args.agent,
                args.model,
                args.effort,
                prompt,
                actual_resume_id,
                worktree,
                task_dir=task_dir,
                add_dirs=[str(d) for d in add_dirs],
                allow_tools=args.allow_tools,
                no_sandbox=args.no_sandbox,
            )
            rc, stdout, stderr, wall_s = _execute_cli(cmd, worktree, timeout=args.max_wall, stall_timeout=args.stall_timeout, kill_leftovers=args.needs_lock)
    except TimeoutError:
        return 75

    if rc != 0 and stderr:
        sys.stderr.write(stderr)

    rec, _ = _record_cli_run(
        log_path=log_path,
        task_dir=task_dir,
        task_id=args.task,
        step=args.step,
        task_type=args.task_type,
        agent=args.agent,
        model=args.model,
        effort=args.effort,
        session_mode=effective_mode,
        fallback_session_id=actual_resume_id,
        delta_session_id=actual_resume_id,
        rc=rc,
        stdout=stdout,
        stderr=stderr,
        wall_s=wall_s,
        workflow_version=workflow_version,
    )
    print(rec["run_id"])
    return rc


if __name__ == "__main__":
    sys.exit(main())
