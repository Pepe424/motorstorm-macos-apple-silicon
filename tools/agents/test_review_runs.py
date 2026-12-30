import contextlib
import io
import json
import sys
import tempfile
import unittest
import unittest.mock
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
        runs, usage = review_runs.load(self.log.read_text())
        by = {r["run_id"]: r for r in runs}
        self.assertEqual(usage, 1)
        self.assertEqual(by["a"]["outcome"], "kept")  # last mark wins
        self.assertIsNone(by["b"]["outcome"])  # unmarked stays flagged
        self.assertEqual(review_runs.build_report(runs, usage, 3)["unmarked"], 1)

    def test_load_filters(self):
        self.write([run("old", ts="2026-11-01T00:00:00Z"), run("new")])
        self.assertEqual([r["run_id"] for r in review_runs.load(self.log.read_text(), since="2026-12")[0]], ["new"])
        self.assertEqual(review_runs.load(self.log.read_text(), workflow_version="9")[0], [])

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
        return self.log.read_text()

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
        runs, _ = review_runs.load(self.log.read_text())
        got = {f["signature"]: f for f in review_runs.failures(runs)}
        self.assertEqual(got["sandbox block"]["count"], 2)
        self.assertEqual(got["stall (exit 125)"]["wasted_wall_s"], 900)
        self.assertEqual(got["exit 2"]["count"], 1)
        self.assertEqual(got["quota limit"]["count"], 1)
        self.assertEqual(review_runs.failures(runs)[0]["signature"], "sandbox block")  # ranked by count

    def _stamp_tasks(self):
        return json.loads(self.log.with_name("review.stamp").read_text())["tasks"]

    def test_every_stamp(self):
        self.write([run(f"r{i}") for i in range(4)])
        rc, out = self.cli("--every", "3")
        self.assertEqual((rc, "review due" in out), (0, True))
        self.cli("--update-stamp")
        self.assertEqual(self._stamp_tasks(), 4)
        rc, out = self.cli("--every", "3")
        self.assertEqual((rc, out), (0, ""))

    def test_570_stamp_never_overwrites_log_and_is_atomic(self):
        self.write([run("a")])
        before = self.log.read_text()
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            rc, _ = self.cli("--update-stamp", "--stamp", str(self.log))
        self.assertEqual((rc, self.log.read_text()), (2, before))
        self.cli("--update-stamp")
        self.assertTrue(self.log.with_name("review.stamp").is_file())
        self.assertFalse([p for p in self.log.parent.iterdir() if p.name.startswith("review.stamp.")])

    def test_571_cadence_counts_tasks_unfiltered(self):
        recs = [run(f"r{i}", ts="2026-11-01T00:00:00Z" if i < 3 else "2026-12-20T00:00:00Z") for i in range(6)]
        for r, t in zip(recs, "AABBCC"):  # six runs, three tasks
            r["task_id"] = t
        self.write(recs)
        self.cli("--update-stamp", "--since", "2026-12")  # filtered report must not set a filtered baseline
        self.assertEqual(self._stamp_tasks(), 3)
        rc, out = self.cli("--every", "1", "--since", "2026-12")
        self.assertEqual(out, "")
        self.write(recs + [run("r9")])
        _, out = self.cli("--every", "1", "--stamp", str(self.log.with_name("review.stamp")))
        self.assertIn("1 tasks since", out)
        self.assertIn(f"--log {self.log}", out)
        self.assertIn("--stamp", out)

    def test_572_unpriced_cost_not_zero(self):
        recs = [run("a", cost=None), run("b", cost=None), run("c", model="p", cost=2.0), run("d", model="p", cost=None)]
        self.write(recs + [mark("a", "rejected", "sandbox blocked")])
        runs, _ = review_runs.load(self.log.read_text())
        rows = {r["model"]: r for r in review_runs.routing(runs, 3)}
        self.assertIsNone(rows["sonnet"]["total_cost"])
        self.assertEqual(rows["p"]["total_cost"], 2.0)
        self.assertIsNone(review_runs.failures(runs)[0]["wasted_cost"])
        md = review_runs.markdown(review_runs.build_report(runs, 0, 3))
        self.assertIn("n/a (unpriced)", md)
        self.assertIn("2.00 (1/2 priced)", md)

    def test_573_schema_invalid_records_do_not_crash(self):
        bad = [[1], 5, "x", {"type": ["run"], "run_id": "z"}, {"type": "run", "run_id": ["u"]},
               {"type": "mark", "run_id": {"k": 1}, "outcome": "kept"},
               {"type": "run", "run_id": "m", "task_id": 7, "agent": 3, "model": ["x"], "task_type": {},
                "cost": "free", "wall_s": "slow", "exit": "no", "ts": 5},
               {"type": "mark", "run_id": "m", "outcome": 4, "failure_cause": 9}]
        self.write(bad + [run("ok")])
        rc, out = self.cli()
        self.assertEqual(rc, 0)
        self.assertIn("2 runs", out)
        self.assertEqual(self.cli("--since", "2026-01")[0], 0)
        rc, out = self.cli("--every", "99")
        self.assertEqual(rc, 0)

    def test_574_cluster_ties_break_by_cost_then_wall(self):
        recs = [run("a", cost=1.0, wall=5), run("b", cost=9.0, wall=5), run("c", cost=None, wall=99)]
        self.write(recs + [mark("a", "rejected", "alpha"), mark("b", "rejected", "beta"), mark("c", "rejected", "gamma")])
        runs, _ = review_runs.load(self.log.read_text())
        self.assertEqual([f["signature"] for f in review_runs.failures(runs)], ["beta", "alpha", "gamma"])

    def test_575_signatures_are_specific(self):
        def sig(cause, **kw):
            return review_runs.signature({"failure_cause": cause, "outcome": "rejected", **kw})
        self.assertEqual(sig("local unit test hits boundary limit"), "local unit test hits boundary limit")
        self.assertEqual(sig("bash unit tests failed"), "bash unit tests failed")
        self.assertEqual(sig("sandbox permission denied"), "sandbox block")
        self.assertEqual(sig("usage limit reached"), "quota limit")
        self.assertEqual(sig("permission denied for Bash(cp -R)"), "permission denial")
        self.assertEqual(sig("took 1250 ms"), "took 1250 ms")

    def test_570_temp_stamp_removed_on_failure(self):
        self.write([run("a")])
        with unittest.mock.patch("os.replace", side_effect=OSError("boom")), self.assertRaises(OSError):
            self.cli("--update-stamp")
        self.assertFalse([p for p in self.log.parent.iterdir() if p.name.startswith("review.stamp")])

    def test_571_snapshot_versioned_stamp_quoted_banner(self):
        self.write([run("a"), run("b")])
        real = review_runs.markdown

        def append_then_render(rep):
            with self.log.open("a") as fh:
                fh.write(json.dumps(run("late")) + "\n")
            return real(rep)
        with unittest.mock.patch.object(review_runs, "markdown", append_then_render):
            self.cli("--update-stamp")
        self.assertEqual(json.loads(self.log.with_name("review.stamp").read_text()), {"version": 1, "tasks": 2})
        self.assertIn("1 tasks since", self.cli("--every", "1")[1])  # late run is not skipped
        self.log.with_name("review.stamp").write_text("7\n")  # old run-count stamp: never read as tasks
        with contextlib.redirect_stderr(io.StringIO()) as err:
            _, out = self.cli("--every", "1")
        self.assertIn("3 tasks since", out)
        self.assertIn("ignoring unversioned", err.getvalue())
        odd = self.log.parent / "my dir" / "s t.stamp"
        _, out = self.cli("--every", "1", "--stamp", str(odd))
        self.assertIn(f"--stamp '{odd}'", out)

    def test_573_nonfinite_and_huge_numbers(self):
        self.write([], raw=['{"type":"run","run_id":"a","cost":1e309,"wall_s":' + "9" * 401 + "}"])
        rc, out = self.cli("--json")
        self.assertEqual(rc, 0)
        self.assertNotIn("Infinity", out)
        self.assertIsNone(json.loads(out)["routing"][0]["median_cost"])
        self.assertEqual(self.cli()[0], 0)

    def test_578_explicit_sandbox_causes(self):
        for cause in ("sandbox-blocked", "sandbox-claude", "sandbox-codex-config"):
            self.assertEqual(review_runs.signature({"failure_cause": cause, "outcome": "rejected"}), "sandbox block")
        cause = "sandboxing disabled; compile failed: permission denied"
        self.assertEqual(review_runs.signature({"failure_cause": cause, "outcome": "rejected"}), "permission denial")

    def test_579_aggregate_overflow(self):
        for v in ("1e308", "1" + "0" * 308):
            raw = ['{"type":"run","run_id":"%s","cost":%s,"wall_s":%s}' % (i, v, v) for i in "ab"]
            raw += ['{"type":"mark","run_id":"%s","outcome":"rejected","failure_cause":"x"}' % i for i in "ab"]
            self.write([], raw=raw)
            rc, out = self.cli("--json")
            rep = json.loads(out)
            self.assertNotIn("Infinity", out)
            self.assertIsNone(rep["routing"][0]["total_cost"])
            self.assertIsNone(rep["failures"][0]["wasted_cost"])
            rc, md = self.cli()
            self.assertEqual(rc, 0)
            self.assertIn("n/a (unpriced)", md)

    def test_575_incidental_words_not_misclassified(self):
        for cause in ("sandboxing disabled; compile failed", "denied by reviewer"):
            self.assertEqual(review_runs.signature({"failure_cause": cause, "outcome": "rejected"}), cause)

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
