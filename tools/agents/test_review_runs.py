import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

AGENTS_DIR = Path(__file__).resolve().parent
if str(AGENTS_DIR) not in sys.path:
    sys.path.insert(0, str(AGENTS_DIR))

import review_runs  # noqa: E402


def run(rid, task_type="code", model="sonnet", cost=1.0, wall=10.0, exit_code=0, ts="2026-12-20T00:00:00Z"):
    return {"type": "run", "run_id": rid, "ts": ts, "workflow_version": "3", "task_type": task_type,
            "agent": "claude", "model": model, "effort": "medium", "cost": cost, "wall_s": wall,
            "exit": exit_code, "outcome": None, "failure_cause": None}


def mark(rid, outcome, cause=None):
    return {"type": "mark", "run_id": rid, "outcome": outcome, "failure_cause": cause, "ts": "2026-12-21T00:00:00Z"}


class ReviewRunsTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.log = Path(self._tmp.name) / "runs.jsonl"

    def write(self, recs, raw=()):
        lines = [json.dumps(r) for r in recs] + list(raw)
        self.log.write_text("\n".join(lines) + "\n")

    def cli(self, *args):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = review_runs.main(["--log", str(self.log), *args])
        return rc, out.getvalue()

    def test_load_joins_last_mark_and_skips_junk(self):
        self.write([run("a"), run("b"), mark("a", "rejected", "bad"), mark("a", "kept"),
                    {"type": "orchestrator_usage", "task_id": "t"}], raw=["", "{not json", "[1]"])
        runs, usage = review_runs.load(self.log)
        by = {r["run_id"]: r for r in runs}
        self.assertEqual(usage, 1)
        self.assertEqual(by["a"]["outcome"], "kept")  # last mark wins
        self.assertIsNone(by["b"]["outcome"])  # unmarked stays flagged
        self.assertEqual(review_runs.build_report(runs, usage, 3)["unmarked"], 1)

    def test_load_filters(self):
        self.write([run("old", ts="2026-11-01T00:00:00Z"), run("new")])
        self.assertEqual([r["run_id"] for r in review_runs.load(self.log, since="2026-12")[0]], ["new"])
        self.assertEqual(review_runs.load(self.log, workflow_version="9")[0], [])

    def test_limit_excluded_from_pass_rate(self):
        recs = [run(f"r{i}") for i in range(5)]
        outs = ["kept", "kept", "rejected", "limit", "limit"]
        runs, _ = review_runs.load(self._write_marked(recs, outs))
        (row,) = review_runs.routing(runs, 3)
        self.assertEqual((row["graded"], row["limit"]), (3, 2))
        self.assertAlmostEqual(row["pass_rate"], 2 / 3)

    def _write_marked(self, recs, outs):
        marks = [mark(r["run_id"], o, None if o == "kept" else "why") for r, o in zip(recs, outs)]
        self.write(recs + marks)
        return self.log

    def test_cheapest_meeting_threshold(self):
        recs = ([run(f"c{i}", model="cheap", cost=0.1) for i in range(3)]
                + [run(f"x{i}", model="mid", cost=0.5) for i in range(3)]
                + [run(f"f{i}", model="flaky", cost=0.01) for i in range(3)]
                + [run(f"s{i}", model="tiny", cost=0.001) for i in range(2)])
        outs = ["kept"] * 6 + ["kept", "rejected", "rejected"] + ["kept"] * 2
        runs, _ = review_runs.load(self._write_marked(recs, outs))
        rows = review_runs.routing(runs, 3)
        picked = [r["model"] for r in rows if r["recommended"]]
        self.assertEqual(picked, ["cheap"])  # flaky <80%, tiny n<min_samples, mid costlier

    def test_failure_clusters(self):
        recs = [run("a", exit_code=125, wall=900), run("b"), run("c"), run("d", exit_code=2), run("e")]
        marks = [mark("b", "escalated", "Sandbox blocked ~/.claude"), mark("c", "escalated", "sandbox-codex-config"),
                 mark("e", "limit", "usage limit")]
        self.write(recs + marks)
        runs, _ = review_runs.load(self.log)
        got = {f["signature"]: f for f in review_runs.failures(runs)}
        self.assertEqual(got["sandbox block"]["count"], 2)
        self.assertEqual(got["stall (exit 125)"]["wasted_wall_s"], 900)
        self.assertEqual(got["exit 2"]["count"], 1)
        self.assertEqual(got["quota limit"]["count"], 1)
        self.assertEqual(review_runs.failures(runs)[0]["signature"], "sandbox block")  # ranked by count

    def test_every_stamp(self):
        self.write([run(f"r{i}") for i in range(4)])
        rc, out = self.cli("--every", "3")
        self.assertEqual((rc, "review due" in out), (0, True))
        self.cli("--update-stamp")
        self.assertEqual(self.log.with_name("review.stamp").read_text().strip(), "4")
        rc, out = self.cli("--every", "3")
        self.assertEqual((rc, out), (0, ""))

    def test_cli_json_and_markdown(self):
        self.write([run("a")] + [mark("a", "kept")])
        rc, out = self.cli("--json", "--min-samples", "1")
        rep = json.loads(out)
        self.assertEqual((rc, rep["runs"], rep["routing"][0]["recommended"]), (0, 1, True))
        rc, out = self.cli()
        self.assertIn("## Routing", out)
        self.assertIn("## Advisory", out)
        self.assertEqual(review_runs.main(["--log", str(self.log.with_name("missing"))]), 2)

    def test_empty_log(self):
        self.log.write_text("")
        rc, out = self.cli()
        self.assertEqual(rc, 0)
        self.assertIn("0 runs", out)


if __name__ == "__main__":
    unittest.main()
