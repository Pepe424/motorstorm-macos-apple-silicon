#!/usr/bin/env python3
"""Read-only offline review of agent-log/runs.jsonl: routing table, failure signatures, advice.

Prints proposals for the orchestrator/user; never edits WORKFLOW.md, templates or scripts.
Only --update-stamp writes (one small stamp file next to the log).
"""
from __future__ import annotations

import argparse
import json
import math
import os
import re
import shlex
import statistics
import sys
import tempfile
from collections import defaultdict
from pathlib import Path

DEFAULT_LOG = Path("~/Developer/motorstorm-work/agent-log/runs.jsonl").expanduser()
GRADED = ("kept", "rejected", "escalated")  # `limit` is quota, not model quality
THRESHOLD = 0.8
STAMP_VERSION = 1
# (regex on failure cause, signature, advice); first match wins.
SIGNATURES = (
    (r"sandbox[ -]blocked|sandbox-(?:claude|codex-config)|sandbox[^\n;:]*(?:not permitted|permission denied)|operation not permitted|worktree directory not found|no_credential",
     "sandbox block",  # before permission: "sandbox permission denied" is a sandbox block
     "Launch headless executors outside the sandbox; sandboxed runs cannot read ~/.claude or ~/.codex."),
    (r"usage limit|rate limit|hit your limit|\bquota\b|\b429\b", "quota limit",
     "Check usage quota before dispatch; relaunch after reset instead of escalating."),
    (r"permission[ -]denied|permission_denials|permission denial|allow-tools|needs approval|requires approval", "permission denial",
     "Put multi-step shell in a Write-created python3 runner script; avoid chained &&/;/| and cp -R under --allow-tools."),
    (r"\bstall(ed)?\b|\bexit 125\b", "stall (exit 125)",
     "Confirm network or a growing session log within 2 minutes of launch; relaunch on the same model."),
)


def _s(v):
    return v if isinstance(v, str) else None


def _n(v):
    if not isinstance(v, (int, float)) or isinstance(v, bool):
        return None
    return _fin(v)


def _fin(v):
    """v if finite and float-representable, else None (NaN/inf/huge ints would crash or print Infinity)."""
    try:
        return v if v is not None and math.isfinite(float(v)) else None
    except OverflowError:
        return None


def _agg(fn, xs):
    """Aggregate that overflows to None (unknown) instead of inf or OverflowError."""
    try:
        return _fin(fn(xs)) if xs else None
    except OverflowError:
        return None


def clean_run(rec: dict) -> dict:
    """Coerce schema-invalid fields to None so one bad record cannot abort the report."""
    run = dict(rec)
    for k in ("task_id", "task_type", "agent", "model", "effort", "failure_cause"):
        run[k] = _s(rec.get(k))
    for k in ("cost", "wall_s"):
        run[k] = _n(rec.get(k))
    ex = rec.get("exit")
    run["exit"] = ex if isinstance(ex, int) and not isinstance(ex, bool) else None
    run["ts"] = _s(rec.get("ts")) or ""
    return run


def task_count(text: str) -> int:
    """Distinct tasks in the whole log text (task_id, falling back to run_id): the unit WORKFLOW.md counts."""
    runs, _ = load(text)
    return len({r["task_id"] or r["run_id"] for r in runs})


def load(text: str, since: str | None = None, workflow_version: str | None = None) -> tuple[list[dict], int]:
    """Return (runs with final outcome/failure_cause from the last mark, orchestrator_usage count)."""
    runs: dict[str, dict] = {}
    marks: dict[str, dict] = {}
    usage = 0
    for line in text.splitlines():
        try:
            rec = json.loads(line)
        except json.JSONDecodeError:
            continue
        if not isinstance(rec, dict):
            continue
        kind = rec.get("type")
        rid = rec.get("run_id")
        if not isinstance(rid, str) or not rid:
            rid = None
        if kind == "run" and rid:
            runs[rid] = clean_run(rec)
        elif kind == "mark" and rid:  # last mark wins
            marks[rid] = {"outcome": _s(rec.get("outcome")), "failure_cause": _s(rec.get("failure_cause"))}
        elif kind == "orchestrator_usage":
            usage += 1
    out = []
    for rid, run in runs.items():
        if since and run["ts"] < since:
            continue
        if workflow_version and str(run.get("workflow_version")) != workflow_version:
            continue
        m = marks.get(rid)
        run["outcome"] = m.get("outcome") if m else None
        run["failure_cause"] = m.get("failure_cause") if m else run.get("failure_cause")
        out.append(run)
    return out, usage


def _nums(runs: list[dict], key: str) -> list[float]:
    return [r[key] for r in runs if isinstance(r.get(key), (int, float)) and not isinstance(r.get(key), bool)]


def routing(runs: list[dict], min_samples: int) -> list[dict]:
    groups: dict[tuple, list[dict]] = defaultdict(list)
    for r in runs:
        groups[tuple(r.get(k) for k in ("task_type", "agent", "model", "effort"))].append(r)
    rows = []
    for key, g in sorted(groups.items(), key=lambda kv: tuple(map(str, kv[0]))):
        n = {o: sum(r["outcome"] == o for r in g) for o in (*GRADED, "limit", "fixed")}
        graded = sum(n[o] for o in GRADED)
        cost, wall = _nums(g, "cost"), _nums(g, "wall_s")
        rows.append({
            "task_type": key[0], "agent": key[1], "model": key[2], "effort": key[3],
            "runs": len(g), "unmarked": sum(r["outcome"] is None for r in g),
            "graded": graded, "limit": n["limit"], "fixed": n["fixed"],
            "pass_rate": n["kept"] / graded if graded else None,
            "median_wall_s": _agg(statistics.median, wall), "total_wall_s": _agg(sum, wall) if wall else 0,
            "median_cost": _agg(statistics.median, cost), "total_cost": _agg(sum, cost), "cost_n": len(cost),
        })
    best: dict[str, tuple] = {}
    for row in rows:
        if row["graded"] < min_samples or row["pass_rate"] is None or row["pass_rate"] < THRESHOLD:
            continue
        # Unpriced runs (codex/agy log no cost) sort last: cost is unknown, not zero.
        score = (row["median_cost"] is None, row["median_cost"] or 0.0, row["median_wall_s"] or 0.0)
        if row["task_type"] not in best or score < best[row["task_type"]][0]:
            best[row["task_type"]] = (score, row)
    for row in rows:
        row["recommended"] = best.get(row["task_type"], (None, None))[1] is row
    return rows


def signature(run: dict) -> str | None:
    cause = (run.get("failure_cause") or "").lower()
    if run.get("exit") == 125:
        return "stall (exit 125)"
    if run.get("outcome") == "limit":
        return "quota limit"
    for pat, name, _ in SIGNATURES:
        if cause and re.search(pat, cause):
            return name
    if cause:
        return cause
    if run.get("outcome") in ("rejected", "escalated", "fixed"):
        return f"{run['outcome']} (no cause)"
    if run.get("exit"):
        return f"exit {run['exit']}"
    return None


def failures(runs: list[dict]) -> list[dict]:
    groups: dict[str, list[dict]] = defaultdict(list)
    for r in runs:
        sig = signature(r)
        if sig:
            groups[sig].append(r)
    advice = {name: text for _, name, text in SIGNATURES}
    rows = []
    for s, g in groups.items():
        cost, wall = _nums(g, "cost"), _nums(g, "wall_s")
        rows.append({"signature": s, "count": len(g), "wasted_cost": _agg(sum, cost), "cost_n": len(cost),
                     "wasted_wall_s": _agg(sum, wall) if wall else 0, "advice": advice.get(s)})
    return sorted(rows, key=lambda x: (-x["count"], -(x["wasted_cost"] or 0.0), -(x["wasted_wall_s"] or 0.0), x["signature"]))


def advisory(routes: list[dict], fails: list[dict]) -> list[str]:
    lines = []
    for r in routes:
        if r["recommended"]:
            cost = f"median cost ${r['median_cost']:.3f}" if r["median_cost"] is not None else "cost not logged"
            lines.append(f"WORKFLOW.md routing: {r['task_type']} -> {r['agent']} {r['model']} {r['effort']} "
                         f"({r['pass_rate']:.0%} pass, n={r['graded']}, {cost}).")
    for f in fails[:8]:
        if f["advice"]:
            lines.append(f"task.md rule for '{f['signature']}' ({f['count']} runs): {f['advice']}")
    return lines


def build_report(runs: list[dict], usage: int, min_samples: int) -> dict:
    routes = routing(runs, min_samples)
    fails = failures(runs)
    return {"runs": len(runs), "unmarked": sum(r["outcome"] is None for r in runs),
            "orchestrator_usage_records": usage, "min_samples": min_samples,
            "routing": routes, "failures": fails, "advice": advisory(routes, fails)}


def _f(v, spec="{:.1f}"):
    return "-" if v is None else spec.format(v)


def _cost(total, priced, n):
    if total is None:
        return "n/a (unpriced)"
    return f"{total:.2f}" if priced == n else f"{total:.2f} ({priced}/{n} priced)"


def markdown(rep: dict) -> str:
    out = [f"# Run review: {rep['runs']} runs, {rep['unmarked']} unmarked, "
           f"{rep['orchestrator_usage_records']} orchestrator_usage records (min samples {rep['min_samples']})", "",
           "## Routing (pass = kept/(kept+rejected+escalated); `limit` and `fixed` excluded)", "",
           "| task_type | agent | model | effort | runs | graded | pass | limit | med wall s | tot wall s "
           "| med cost | tot cost | pick |",
           "|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in rep["routing"]:
        out.append(f"| {r['task_type']} | {r['agent']} | {r['model']} | {r['effort']} | {r['runs']} | {r['graded']} | "
                   f"{_f(r['pass_rate'], '{:.0%}')} | {r['limit']} | {_f(r['median_wall_s'])} | {_f(r['total_wall_s'], '{:.0f}')} | "
                   f"{_f(r['median_cost'], '{:.3f}')} | {_cost(r['total_cost'], r['cost_n'], r['runs'])} | "
                   f"{'**yes**' if r['recommended'] else ''} |")
    out += ["", "## Failure signatures", "", "| signature | count | wasted cost | wasted wall s |", "|---|---|---|---|"]
    out += [f"| {f['signature']} | {f['count']} | {_cost(f['wasted_cost'], f['cost_n'], f['count'])} | "
            f"{_f(f['wasted_wall_s'], '{:.0f}')} |"
            for f in rep["failures"]]
    out += ["", "## Advisory (read-only proposals; edit WORKFLOW.md / task.md yourself)", ""]
    out += [f"- {a}" for a in rep["advice"]] or ["- none"]
    return "\n".join(out) + "\n"


def read_stamp(stamp: Path) -> int:
    """Task count from a versioned stamp; missing, old bare-integer (run count) or corrupt stamps count as 0."""
    try:
        d = json.loads(stamp.read_text())
    except (OSError, ValueError):
        return 0
    ok = isinstance(d, dict) and d.get("version") == STAMP_VERSION and isinstance(d.get("tasks"), int)
    if not ok:
        sys.stderr.write(f"ignoring unversioned or invalid stamp {stamp}; counting from 0\n")
    return d["tasks"] if ok else 0


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--log", type=Path, default=DEFAULT_LOG)
    p.add_argument("--since", help="only runs with ts >= this ISO prefix, e.g. 2026-12-01")
    p.add_argument("--workflow-version")
    p.add_argument("--min-samples", type=int, default=3)
    fmt = p.add_mutually_exclusive_group()
    fmt.add_argument("--json", action="store_true")
    fmt.add_argument("--markdown", action="store_true", help="default")
    p.add_argument("--every", type=int, metavar="N",
                   help="print a banner only if >= N tasks since the stamp, then exit 0")
    p.add_argument("--stamp", type=Path, help="stamp file (default: review.stamp next to the log)")
    p.add_argument("--update-stamp", action="store_true",
                   help="after reporting, record the unfiltered task count in the stamp")
    a = p.parse_args(argv)
    if not a.log.is_file():
        sys.stderr.write(f"log not found: {a.log}\n")
        return 2
    stamp = (a.stamp or a.log.with_name("review.stamp")).resolve()
    if a.update_stamp and stamp == a.log.resolve():
        sys.stderr.write(f"refusing to overwrite the log with the stamp: {stamp}\n")
        return 2
    text = a.log.read_text(encoding="utf-8")  # one snapshot drives the report, cadence and stamp
    if a.every:  # cadence counts distinct tasks over the whole log; --since/--workflow-version never apply
        last = read_stamp(stamp)
        due = task_count(text) - last
        if due >= a.every:
            extra = f" --log {shlex.quote(str(a.log))}" + (f" --stamp {shlex.quote(str(a.stamp))}" if a.stamp else "")
            print(f"Run log review due: {due} tasks since last review. "
                  f"Run: python3 tools/agents/review_runs.py{extra} --update-stamp")
        return 0
    runs, usage = load(text, a.since, a.workflow_version)
    rep = build_report(runs, usage, a.min_samples)
    sys.stdout.write(json.dumps(rep, indent=2) + "\n" if a.json else markdown(rep))
    if a.update_stamp:  # always the unfiltered task count, so filters cannot corrupt the baseline
        fd, tmp = tempfile.mkstemp(dir=stamp.parent, prefix=stamp.name + ".")
        try:
            with os.fdopen(fd, "w") as fh:
                json.dump({"version": STAMP_VERSION, "tasks": task_count(text)}, fh)
                fh.write("\n")
            os.replace(tmp, stamp)
        finally:
            if os.path.exists(tmp):
                os.unlink(tmp)
    return 0


if __name__ == "__main__":
    sys.exit(main())
