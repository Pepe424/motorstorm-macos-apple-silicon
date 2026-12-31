import argparse
import contextlib
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from contextlib import redirect_stderr, redirect_stdout
from datetime import datetime
from pathlib import Path
from unittest import mock

AGENTS_DIR = Path(__file__).resolve().parent
if str(AGENTS_DIR) not in sys.path:
    sys.path.insert(0, str(AGENTS_DIR))

import run_task  # noqa: E402


EXPECTED_RECORD_KEYS = {
    "type",
    "run_id",
    "ts",
    "workflow_version",
    "task_id",
    "step",
    "task_type",
    "agent",
    "model",
    "effort",
    "session_id",
    "session_mode",
    "tokens_in",
    "tokens_out",
    "cost",
    "wall_s",
    "exit",
    "outcome",
    "failure_cause",
}


class TestRecordLogMark(unittest.TestCase):
    def test_build_record_fields(self):
        rec = run_task.build_record(
            task_id="t-100",
            step="implement",
            task_type="code",
            agent="claude",
            model="haiku",
            effort="low",
            session_id="sess-abc",
            session_mode="new",
            usage={
                "tokens_in": 120,
                "tokens_out": 34,
                "cost": 0.0012,
                "limit_hit": False,
                "extra_prompt_leak": "secret",
            },
            wall_s=1.25,
            exit=0,
            workflow_version="1",
        )
        self.assertEqual(set(rec.keys()), EXPECTED_RECORD_KEYS)
        self.assertEqual(rec["type"], "run")
        self.assertRegex(rec["run_id"], r"^r-[0-9a-f]{12}$")
        parsed_ts = datetime.fromisoformat(rec["ts"].replace("Z", "+00:00"))
        self.assertIsNotNone(parsed_ts.tzinfo)
        self.assertEqual(rec["workflow_version"], "1")
        self.assertEqual(rec["tokens_in"], 120)
        self.assertEqual(rec["tokens_out"], 34)
        self.assertEqual(rec["cost"], 0.0012)
        self.assertEqual(rec["wall_s"], 1.25)
        self.assertEqual(rec["exit"], 0)
        self.assertIsNone(rec["outcome"])
        self.assertIsNone(rec["failure_cause"])
        self.assertNotIn("extra_prompt_leak", rec)
        self.assertNotIn("limit_hit", rec)

    def test_append_is_one_line_each(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "sub" / "runs.jsonl"
            errors = []

            def worker(tid: int):
                try:
                    for i in range(50):
                        rec = run_task.build_record(
                            task_id=f"t-{tid}",
                            step=f"s-{i}",
                            task_type="code",
                            agent="claude",
                            model="haiku",
                            effort="low",
                            session_id=None,
                            session_mode="new",
                            usage={"tokens_in": i, "tokens_out": 1, "cost": None},
                            wall_s=0.1,
                            exit=0,
                            workflow_version="1",
                        )
                        run_task.append_record(log, rec)
                except BaseException as exc:  # pragma: no cover
                    errors.append(exc)

            threads = [threading.Thread(target=worker, args=(t,)) for t in range(4)]
            for th in threads:
                th.start()
            for th in threads:
                th.join()

            self.assertEqual(errors, [])
            lines = log.read_text(encoding="utf-8").splitlines()
            self.assertEqual(len(lines), 200)
            parsed = [json.loads(line) for line in lines]
            self.assertEqual(len({p["run_id"] for p in parsed}), 200)

    def test_mark_appends_mark_record(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "runs.jsonl"
            rec = run_task.build_record(
                task_id="t-1",
                step="test",
                task_type="code",
                agent="codex",
                model="m",
                effort="low",
                session_id="s-1",
                session_mode="new",
                usage={"tokens_in": 10, "tokens_out": 5, "cost": None},
                wall_s=0.5,
                exit=0,
                workflow_version="1",
            )
            run_task.append_record(log, rec)
            run_task.mark(log, rec["run_id"], "rejected", "failed unit tests")

            lines = [json.loads(l) for l in log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(len(lines), 2)
            mark_rec = lines[1]
            self.assertEqual(
                set(mark_rec.keys()),
                {"type", "run_id", "outcome", "failure_cause", "ts"},
            )
            self.assertEqual(mark_rec["type"], "mark")
            self.assertEqual(mark_rec["run_id"], rec["run_id"])
            self.assertEqual(mark_rec["outcome"], "rejected")
            self.assertEqual(mark_rec["failure_cause"], "failed unit tests")
            self.assertTrue(re.match(r"^\d{4}-\d{2}-\d{2}T", mark_rec["ts"]))

    def test_mark_unknown_run_raises(self):
        with tempfile.TemporaryDirectory() as tmp:
            missing_log = Path(tmp) / "missing.jsonl"
            with self.assertRaises(KeyError):
                run_task.mark(missing_log, "r-000000000000", "kept", None)
            self.assertFalse(missing_log.exists())

            log = Path(tmp) / "runs.jsonl"
            rec = run_task.build_record(
                task_id="t-1",
                step="s",
                task_type="code",
                agent="claude",
                model="haiku",
                effort="low",
                session_id=None,
                session_mode="new",
                usage={},
                wall_s=0.1,
                exit=0,
                workflow_version="1",
            )
            run_task.append_record(log, rec)
            before = log.read_text(encoding="utf-8")
            with self.assertRaises(KeyError):
                run_task.mark(log, "r-ffffffffffff", "kept", None)
            self.assertEqual(log.read_text(encoding="utf-8"), before)

    def test_mark_rejects_bad_outcome(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "runs.jsonl"
            rec = run_task.build_record(
                task_id="t-1",
                step="s",
                task_type="code",
                agent="claude",
                model="haiku",
                effort="low",
                session_id=None,
                session_mode="new",
                usage={},
                wall_s=0.1,
                exit=0,
                workflow_version="1",
            )
            run_task.append_record(log, rec)
            before = log.read_text(encoding="utf-8")
            with self.assertRaises(ValueError):
                run_task.mark(log, rec["run_id"], "bogus", "some cause")
            self.assertEqual(log.read_text(encoding="utf-8"), before)

    def test_mark_non_kept_requires_cause(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "runs.jsonl"
            rec = run_task.build_record(
                task_id="t-1",
                step="s",
                task_type="code",
                agent="claude",
                model="haiku",
                effort="low",
                session_id=None,
                session_mode="new",
                usage={},
                wall_s=0.1,
                exit=0,
                workflow_version="1",
            )
            run_task.append_record(log, rec)
            before = log.read_text(encoding="utf-8")
            for bad_cause in (None, "", "   "):
                with self.assertRaises(ValueError):
                    run_task.mark(log, rec["run_id"], "rejected", bad_cause)
            self.assertEqual(log.read_text(encoding="utf-8"), before)
            run_task.mark(log, rec["run_id"], "kept", None)
            self.assertEqual(len(log.read_text(encoding="utf-8").splitlines()), 2)

    def test_workflow_version_missing(self):
        with tempfile.TemporaryDirectory() as tmp:
            missing = Path(tmp) / "WORKFLOW.md"
            self.assertEqual(run_task.read_workflow_version(missing), "unknown")

            no_header = Path(tmp) / "NOHEADER.md"
            no_header.write_text("# Workflow\nSome text\n", encoding="utf-8")
            self.assertEqual(run_task.read_workflow_version(no_header), "unknown")

            valid = Path(tmp) / "VALID.md"
            valid.write_text("workflow_version: 1\n\n# Workflow\n", encoding="utf-8")
            self.assertEqual(run_task.read_workflow_version(valid), "1")


class TestCLICommandsAndParsing(unittest.TestCase):
    FIXTURES = AGENTS_DIR / "fixtures"

    def test_parse_claude_fixture(self):
        raw = (self.FIXTURES / "claude.json").read_text(encoding="utf-8")
        parsed = run_task.parse_output("claude", raw)
        self.assertEqual(parsed["session_id"], "11111111-1111-4111-8111-111111111111")
        self.assertEqual(parsed["tokens_in"], 2 + 23699 + 11370)
        self.assertEqual(parsed["tokens_out"], 4)
        self.assertAlmostEqual(parsed["cost"], 0.0048557)
        self.assertFalse(parsed["limit_hit"])

    def test_parse_codex_fixture(self):
        raw = (self.FIXTURES / "codex.jsonl").read_text(encoding="utf-8")
        parsed = run_task.parse_output("codex", raw)
        self.assertEqual(parsed["session_id"], "33333333-3333-4333-8333-333333333333")
        self.assertEqual(parsed["tokens_in"], 20440)
        self.assertEqual(parsed["tokens_out"], 5)
        self.assertIsNone(parsed["cost"])
        self.assertFalse(parsed["limit_hit"])

    def test_parse_agy_fixture(self):
        raw = (self.FIXTURES / "agy.json").read_text(encoding="utf-8")
        parsed = run_task.parse_output("agy", raw)
        self.assertEqual(parsed["session_id"], "44444444-4444-4444-8444-444444444444")
        self.assertEqual(parsed["tokens_in"], 13100)
        self.assertEqual(parsed["tokens_out"], 2)
        self.assertIsNone(parsed["cost"])
        self.assertFalse(parsed["limit_hit"])

    def test_parse_garbage(self):
        for agent in ("claude", "codex", "agy"):
            for payload in ("not json", ""):
                parsed = run_task.parse_output(agent, payload)
                self.assertEqual(
                    parsed,
                    {
                        "session_id": None,
                        "tokens_in": None,
                        "tokens_out": None,
                        "cost": None,
                        "limit_hit": False,
                    },
                )

    def test_parse_limit_message(self):
        claude_err = json.dumps(
            {
                "type": "result",
                "is_error": True,
                "subtype": "error",
                "api_error_status": 429,
                "result": "You've hit your usage limit",
            }
        )
        self.assertTrue(run_task.parse_output("claude", claude_err)["limit_hit"])

        codex_err = "\n".join(
            [
                '{"type":"thread.started","thread_id":"33333333-3333-4333-8333-333333333333"}',
                '{"type":"error","message":"You\'ve hit your usage limit for Codex."}',
                '{"type":"turn.failed","error":{"message":"You\'ve hit your usage limit"}}',
            ]
        )
        parsed_codex = run_task.parse_output("codex", codex_err)
        self.assertTrue(parsed_codex["limit_hit"])
        self.assertEqual(parsed_codex["session_id"], "33333333-3333-4333-8333-333333333333")

        agy_err = json.dumps(
            {
                "conversation_id": "44444444-4444-4444-8444-444444444444",
                "status": "ERROR",
                "error": "Quota exceeded (429 rate limit)",
            }
        )
        self.assertTrue(run_task.parse_output("agy", agy_err)["limit_hit"])

        self.assertTrue(run_task.parse_output("claude", "Error: rate limit exceeded")["limit_hit"])

        benign = json.dumps(
            {
                "type": "result",
                "subtype": "success",
                "is_error": False,
                "session_id": "s-ok",
                "result": "The code handles rate limit errors properly.",
                "usage": {"input_tokens": 10, "output_tokens": 5},
            }
        )
        self.assertFalse(run_task.parse_output("claude", benign)["limit_hit"])

        codex_transient = "\n".join(
            [
                '{"type":"thread.started","thread_id":"33333333-3333-4333-8333-333333333333"}',
                '{"type":"error","message":"429 rate limit exceeded, retrying..."}',
                '{"type":"turn.completed","usage":{"input_tokens":100,"output_tokens":5}}',
            ]
        )
        parsed_transient = run_task.parse_output("codex", codex_transient)
        self.assertFalse(parsed_transient["limit_hit"])
        self.assertEqual(parsed_transient["tokens_in"], 100)

    def test_build_cmd_resume_claude(self):
        task_dir = Path("/tmp/tasks/t-1")
        cmd_new = run_task.build_cmd("claude", "haiku", "low", "Do work", None, Path("/tmp/wt"), task_dir)
        self.assertEqual(cmd_new[0], "claude")
        self.assertIn("--model", cmd_new)
        self.assertIn("haiku", cmd_new)
        self.assertIn("--effort", cmd_new)
        self.assertIn("low", cmd_new)
        self.assertEqual(cmd_new[cmd_new.index("--permission-mode") + 1], "acceptEdits")
        self.assertEqual(cmd_new[cmd_new.index("--add-dir") + 1], str(task_dir))
        self.assertNotIn("--resume", cmd_new)
        self.assertEqual(cmd_new[-2:], ["--", "Do work"])

        cmd = run_task.build_cmd("claude", "haiku", "low", "Do work", "sess-1", Path("/tmp/wt"), task_dir)
        idx = cmd.index("--resume")
        self.assertEqual(cmd[idx + 1], "sess-1")
        self.assertEqual(cmd[cmd.index("--permission-mode") + 1], "acceptEdits")
        self.assertEqual(cmd[-2:], ["--", "Do work"])

    def test_build_cmd_resume_codex(self):
        task_dir = Path("/tmp/tasks/t-1")
        cmd_new = run_task.build_cmd("codex", "gpt-6.2-sol", "low", "Do work", None, Path("/tmp/wt"), task_dir)
        self.assertEqual(cmd_new[:3], ["codex", "exec", "--json"])
        self.assertIn("-C", cmd_new)
        self.assertEqual(cmd_new[cmd_new.index("-s") + 1], "workspace-write")
        self.assertEqual(cmd_new[cmd_new.index("--add-dir") + 1], str(task_dir))
        self.assertIn("model_reasoning_effort=low", cmd_new)
        self.assertEqual(cmd_new[-1], "Do work")

        cmd = run_task.build_cmd("codex", "gpt-6.2-sol", "medium", "Do work", "thread-1", Path("/tmp/wt"), task_dir)
        self.assertEqual(cmd[:4], ["codex", "exec", "resume", "--json"])
        self.assertNotIn("-C", cmd)
        self.assertNotIn("-s", cmd)
        self.assertNotIn("--add-dir", cmd)
        self.assertIn("model_reasoning_effort=medium", cmd)
        self.assertEqual(cmd[-2:], ["thread-1", "Do work"])

    def test_no_sandbox_codex_only(self):
        wt = Path("/tmp/wt")
        new = run_task.build_cmd("codex", "m", "low", "Do work", None, wt, no_sandbox=True)
        self.assertEqual(new[new.index("-s") + 1], "danger-full-access")
        with self.assertRaisesRegex(ValueError, "--no-sandbox is not supported by codex exec resume"):
            run_task.build_cmd("codex", "m", "low", "Do work", "thread-1", wt, no_sandbox=True)
        for agent in ("claude", "agy"):
            with self.assertRaisesRegex(ValueError, "--no-sandbox is not supported"):
                run_task.build_cmd(agent, "m", "low", "Do work", None, wt, no_sandbox=True)

    def test_build_cmd_resume_agy(self):
        task_dir = Path("/tmp/tasks/t-1")
        cmd_new = run_task.build_cmd("agy", "gemini-4-carbon-low", "low", "Do work", None, Path("/tmp/wt"), task_dir)
        self.assertEqual(cmd_new[0], "agy")
        self.assertNotIn("-p", cmd_new)
        self.assertNotIn("--conversation", cmd_new)
        self.assertEqual(cmd_new[cmd_new.index("--output-format") + 1], "json")
        self.assertEqual(cmd_new[cmd_new.index("--mode") + 1], "auto")
        self.assertEqual(cmd_new[cmd_new.index("--add-dir") + 1], str(task_dir))
        self.assertIn("--effort", cmd_new)
        self.assertEqual(cmd_new[-1], "-p=Do work")

        cmd = run_task.build_cmd("agy", "gemini-4-carbon-low", "low", "Do work", "conv-1", Path("/tmp/wt"), task_dir)
        self.assertNotIn("-p", cmd)
        idx = cmd.index("--conversation")
        self.assertEqual(cmd[idx + 1], "conv-1")
        self.assertEqual(cmd[cmd.index("--output-format") + 1], "json")
        self.assertEqual(cmd[cmd.index("--mode") + 1], "auto")
        self.assertEqual(cmd[cmd.index("--add-dir") + 1], str(task_dir))
        self.assertIn("--model", cmd)
        self.assertIn("--effort", cmd)
        self.assertEqual(cmd[-1], "-p=Do work")

    def test_compact_cmd(self):
        c_claude = run_task.compact_cmd("claude", "sess-1")
        self.assertIsNotNone(c_claude)
        self.assertEqual(c_claude[:2], ["claude", "-p"])
        self.assertIn("--resume", c_claude)
        self.assertIn("sess-1", c_claude)
        self.assertIn("/compact", c_claude)

        self.assertIsNone(run_task.compact_cmd("codex", "thread-1"))

        c_agy = run_task.compact_cmd("agy", "conv-1")
        self.assertEqual(c_agy, ["agy", "--output-format", "json", "--conversation", "conv-1", "-p=/compact"])


class TestExecuteCliHang(unittest.TestCase):
    """Regression tests for #292: a run that never starts must not block forever."""

    def _run(self, code, **kwargs):
        return run_task._execute_cli([sys.executable, "-c", code], Path.cwd(), **kwargs)

    def test_agent_stdin_is_closed_when_launcher_stdin_stays_open(self):
        read_end, write_end = os.pipe()
        saved = os.dup(0)
        try:
            os.dup2(read_end, 0)
            rc, out, _, _ = self._run("import sys; sys.stdin.read(); print('started')", timeout=20)
        finally:
            os.dup2(saved, 0)
            for fd in (saved, read_end, write_end):
                os.close(fd)
        self.assertEqual((rc, out), (0, "started\n"))

    def test_idle_agent_and_its_children_are_killed(self):
        code = (
            "import subprocess, time; p = subprocess.Popen(['sleep', '60']);"
            "print(p.pid, flush=True); time.sleep(60)"
        )
        rc, out, err, wall = self._run(code, stall_timeout=2)
        self.assertEqual(rc, 125)
        self.assertIn("STALLED", err)
        self.assertLess(wall, 20)
        time.sleep(0.2)
        with self.assertRaises(ProcessLookupError):
            os.kill(int(out), 0)

    def test_busy_child_keeps_a_quiet_agent_alive(self):
        burn = "import time; e = time.time() + 8\nwhile time.time() < e: pass"
        code = f"import subprocess, sys; subprocess.run([sys.executable, '-c', {burn!r}]); print('done')"
        rc, out, _, _ = self._run(code, stall_timeout=4)
        self.assertEqual((rc, out), (0, "done\n"))

    LEFTOVER = (
        "import subprocess, time; p = subprocess.Popen(['sleep', '30'], start_new_session=True);"
        "print(p.pid, flush=True); time.sleep(1.5)"
    )

    def _alive(self, pid):
        time.sleep(0.2)
        try:
            os.kill(pid, 0)
            return True
        except ProcessLookupError:
            return False

    def test_leftover_child_does_not_delay_result_and_dies_only_with_the_lock(self):
        for locked in (True, False):
            with self.subTest(locked=locked), mock.patch.object(run_task, "SAMPLE_S", 0.3):
                rc, out, _, wall = self._run(self.LEFTOVER, timeout=20, kill_leftovers=locked)
                alive = self._alive(int(out))
                if alive:
                    os.kill(int(out), 9)
                self.assertEqual((rc, alive), (0, not locked))
                self.assertLess(wall, 10)

    def test_reparented_child_is_killed_on_stall(self):
        code = (
            "import subprocess, time; subprocess.Popen(['/bin/sh', '-c', 'sleep 30 & echo $!; sleep 1']);"
            "time.sleep(30)"
        )
        with mock.patch.object(run_task, "SAMPLE_S", 0.3):
            rc, out, _, _ = self._run(code, stall_timeout=3)
        self.assertEqual(rc, 125)
        self.assertFalse(self._alive(int(out)))

    def test_new_output_counts_as_activity(self):
        code = "import time\nfor i in range(20): print(i, flush=True); time.sleep(0.2)"
        with mock.patch.object(run_task, "SAMPLE_S", 0.3):
            rc, out, _, _ = self._run(code, stall_timeout=1.5)
        self.assertEqual((rc, len(out.split())), (0, 20))

    def test_stall_is_detected_without_ps(self):
        with mock.patch.object(run_task._ProcessTree, "sample", return_value=None):
            rc, _, err, wall = self._run("import time; time.sleep(30)", stall_timeout=1)
        self.assertEqual(rc, 125)
        self.assertLess(wall, 10)

    def test_child_that_detaches_at_once_is_killed_with_the_lock(self):
        # Never seen under its parent, so only the mark in its environment finds it.
        sleeper = f"{sys.executable} -c 'import time; time.sleep(30)'"
        code = f"import subprocess; subprocess.run(['/bin/sh', '-c', {sleeper + ' & echo $!'!r}])"
        rc, out, _, _ = self._run(code, kill_leftovers=True)
        self.assertEqual(rc, 0)
        self.assertFalse(self._alive(int(out)))

    def test_unusable_ps_output_does_not_lose_the_run(self):
        for text in ("", "1 2 3 4\n", "a b c d e f g h i j\n"):
            with self.subTest(text=text), mock.patch.object(run_task.subprocess, "check_output", return_value=text):
                rc, _, _, wall = self._run("import time; time.sleep(30)", timeout=1)
                self.assertEqual(rc, 124)
                self.assertLess(wall, 15)

    def test_late_output_of_a_leftover_child_does_not_replace_the_result(self):
        writer = "import time\nfor i in range(300): print('LATE', flush=True); time.sleep(0.01)"
        code = (
            "import subprocess, sys; print('ORIGINAL', flush=True);"
            f"subprocess.Popen([sys.executable, '-c', {writer!r}])"
        )
        rc, out, _, _ = self._run(code)
        self.assertEqual((rc, out.split("\n")[0]), (0, "ORIGINAL"))

    def test_agent_that_survives_sigkill_does_not_block_the_runner(self):
        def stuck(proc, timeout=None):
            if timeout is None:
                raise AssertionError("unbounded wait")
            time.sleep(0.2)
            proc.poll()
            raise subprocess.TimeoutExpired("agent", timeout)

        with mock.patch.dict(os.environ, {"RUN_TASK_DISABLE_LLDB_GUARD": "1"}), mock.patch.object(
            run_task._ProcessTree, "sample", return_value=None
        ), mock.patch.object(subprocess.Popen, "wait", stuck):
            rc, _, err, _ = self._run("import time; time.sleep(30)", timeout=0.5)
        self.assertEqual(rc, 124)
        self.assertIn("timed out", err)

    LATE_CHILD = (
        "import subprocess, time; time.sleep(1);"
        "print(subprocess.Popen(['/bin/sleep', '30']).pid, flush=True); time.sleep(30)"
    )

    def test_child_started_after_the_last_sample_is_killed_at_the_wall_limit(self):
        # macOS hides the environment of /bin/sleep, so only its live parent leads to it (#328).
        rc, out, _, _ = self._run(self.LATE_CHILD, timeout=2.5)
        self.assertEqual(rc, 124)
        self.assertFalse(self._alive(int(out)))

    def test_stopped_children_are_killed_when_ps_stops_answering(self):
        real, calls = run_task._ProcessTree.sample, []

        def sample(tree):
            calls.append(1)
            return real(tree) if len(calls) <= 2 else None

        with mock.patch.object(run_task._ProcessTree, "sample", sample):
            rc, out, _, _ = self._run(self.LATE_CHILD, timeout=2.5)
        self.assertEqual(rc, 124)
        self.assertFalse(self._alive(int(out)))

    def test_cleanup_kills_exactly_what_it_stopped_when_ps_is_unreliable(self):
        one, both = {1: 0.0}, {1: 0.0, 2: 0.0}
        cases = {  # listings, pids already gone, pids killed
            "gone before the stop (#334)": ([both, None], {2}, {1}),
            "child found after a failed listing (#335)": ([one, None, both, both, {}], set(), {1, 2}),
            "listing without stopped processes (#336)": ([both, {}], set(), {1, 2}),
            "child missing from one listing (#343)": ([one, one, both, both, both, {}], set(), {1, 2}),
            "nothing left": ([{}], set(), set()),
        }
        for name, (listings, gone, killed) in cases.items():
            sent = []

            def kill(pid, sig):
                if pid in gone and sig == run_task.signal.SIGSTOP:  # later the pid may be reused
                    raise ProcessLookupError
                sent.append((sig, pid))

            answers = iter(listings)
            with self.subTest(name), mock.patch.object(run_task.time, "sleep"), mock.patch.object(
                run_task._ProcessTree, "sample", side_effect=lambda: next(answers, listings[-1])
            ), mock.patch.object(run_task.os, "kill", kill):
                run_task._ProcessTree(1).kill()
                stops = [(run_task.signal.SIGSTOP, pid) for pid in sorted(killed)]
                kills = [(run_task.signal.SIGKILL, pid) for pid in sorted(killed)]
                self.assertEqual(sent, stops + kills)

    def test_cleanup_waits_for_exit_when_ps_fails_after_the_kill(self):
        one = {1: 0.0}
        with mock.patch.object(run_task.time, "sleep"), mock.patch.object(run_task.os, "kill"), mock.patch.object(
            run_task._ProcessTree, "sample", side_effect=[one, one, one, None, one, {}]
        ) as sample:
            run_task._ProcessTree(1).kill()
        self.assertEqual(sample.call_count, 6)

    def test_reused_pid_is_not_killed(self):
        other = subprocess.Popen(["sleep", "30"])
        try:
            tree = run_task._ProcessTree(1 << 30)
            tree.started = {other.pid: "Thu Jan  1 00:00:00 1970"}
            tree.kill()
            self.assertIsNone(other.poll())
        finally:
            other.kill()
            other.wait()

    def test_wall_limit_keeps_partial_output_with_incomplete_utf8(self):
        code = "import sys, time; sys.stdout.buffer.write(b'ok\\xe2'); sys.stdout.flush(); time.sleep(30)"
        rc, out, err, wall = self._run(code, timeout=1.5)
        self.assertEqual((rc, out), (124, "ok\ufffd"))
        self.assertIn("timed out", err)
        self.assertLess(wall, 8)

    def test_stall_timeout_argument_rejects_bad_values(self):
        for bad in ("-15", "nan", "inf"):
            with self.subTest(bad=bad), self.assertRaises(argparse.ArgumentTypeError):
                run_task._seconds_arg(bad)
        self.assertEqual(run_task._seconds_arg("0"), 0)

    def test_cpu_time_formats(self):
        self.assertEqual(run_task._cpu_seconds("1:02.50"), 62.5)
        self.assertEqual(run_task._cpu_seconds("1-02:03:04"), 93784)


class TestRunnerMain(unittest.TestCase):
    FIXTURES = AGENTS_DIR / "fixtures"

    def _setup_env(self, tmp: str):
        root = Path(tmp)
        tasks_dir = root / "agent-tasks"
        task_dir = tasks_dir / "t-001"
        task_dir.mkdir(parents=True)
        (task_dir / "task.md").write_text("UNIQUE_TASK_SENTINEL Fix thing.\n", encoding="utf-8")

        workflow = root / "WORKFLOW.md"
        workflow.write_text(
            "workflow_version: 1\n\n## Roles\nOrchestrator.\n\n"
            "## Standing rules\nAlways check pgrep -x MotorStormRecomp.\n\n"
            "## Later\nOff.\n",
            encoding="utf-8",
        )
        log = root / "agent-log" / "runs.jsonl"
        lock_file = root / "agent-lock"
        bin_dir = root / "bin"
        bin_dir.mkdir()
        argv_log = root / "argv.log"
        return root, tasks_dir, workflow, log, lock_file, bin_dir, argv_log

    def _make_fake_cli(self, bin_dir: Path, name: str, script_body: str) -> Path:
        path = bin_dir / name
        path.write_text("#!/usr/bin/env bash\nset -euo pipefail\n" + script_body, encoding="utf-8")
        path.chmod(0o755)
        return path

    def _run_main(self, argv: list[str], bin_dir: Path | None = None):
        old_path = os.environ.get("PATH")
        if bin_dir is not None:
            os.environ["PATH"] = f"{bin_dir}:{old_path or ''}"
        out_buf = io.StringIO()
        err_buf = io.StringIO()
        try:
            with redirect_stdout(out_buf), redirect_stderr(err_buf):
                rc = run_task.main(argv)
        finally:
            if bin_dir is not None:
                if old_path is None:
                    os.environ.pop("PATH", None)
                else:
                    os.environ["PATH"] = old_path
        return rc, out_buf.getvalue(), err_buf.getvalue()

    def test_executor_flags_reach_supported_harnesses(self):
        for agent in ("claude", "codex", "agy"):
            with self.subTest(agent=agent), tempfile.TemporaryDirectory() as tmp:
                root, tasks_dir, workflow, log, _, _, _ = self._setup_env(tmp)
                extra_dirs = [root / "extra source", root / "reference"]
                for directory in extra_dirs:
                    directory.mkdir()
                paths = [str(directory.resolve()) for directory in extra_dirs]
                tools = ["Bash(git diff *)", "Read"]
                argv = [
                    "--task", "t-001", "--step", "impl", "--task-type", "code",
                    "--agent", agent, "--model", "test", "--effort", "low",
                    "--worktree", str(root), "--tasks-dir", str(tasks_dir),
                    "--workflow", str(workflow), "--log", str(log),
                    "--add-dir", paths[0], "--add-dir", paths[1],
                ]
                if agent == "claude":
                    argv.extend(["--allow-tools", tools[0], "--allow-tools", tools[1]])
                with mock.patch.object(run_task, "_execute_cli", return_value=(0, "", "", 0)) as execute:
                    rc, _, err = self._run_main(argv)
                self.assertEqual(rc, 0, err)
                cmd = execute.call_args.args[0]
                task_dir = str((tasks_dir / "t-001").resolve())
                if agent == "claude":
                    index = cmd.index("--add-dir")
                    self.assertEqual(cmd[index + 1:index + 4], [task_dir, *paths])
                    index = cmd.index("--allowedTools")
                    self.assertEqual(cmd[index + 1:index + 3], tools)
                    self.assertEqual(cmd[-2], "--")
                else:
                    self.assertEqual(
                        [cmd[i + 1] for i, val in enumerate(cmd) if val == "--add-dir"],
                        [task_dir, *paths],
                    )

    def test_add_dir_is_resolved_relative_to_caller(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, _, _, _ = self._setup_env(tmp)
            caller = root / "caller"
            extra = caller / "extra"
            extra.mkdir(parents=True)
            original_cwd = Path.cwd()
            try:
                os.chdir(caller)
                with mock.patch.object(run_task, "_execute_cli", return_value=(0, "", "", 0)) as execute:
                    rc, _, err = self._run_main([
                        "--task", "t-001", "--step", "impl", "--task-type", "code",
                        "--agent", "codex", "--model", "test", "--effort", "low",
                        "--worktree", str(root), "--tasks-dir", str(tasks_dir),
                        "--workflow", str(workflow), "--log", str(log),
                        "--add-dir", "extra",
                    ])
            finally:
                os.chdir(original_cwd)
            self.assertEqual(rc, 0, err)
            cmd = execute.call_args.args[0]
            self.assertIn(str(extra.resolve()), [cmd[i + 1] for i, val in enumerate(cmd) if val == "--add-dir"])

    def test_add_dir_rejects_missing_directory(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            missing = root / "missing"
            rc, _, err = self._run_main([
                "--task", "t-001", "--step", "impl", "--task-type", "code",
                "--agent", "codex", "--model", "test", "--effort", "low",
                "--worktree", str(root), "--add-dir", str(missing),
            ])
            self.assertEqual(rc, 2)
            self.assertIn(f"--add-dir directory not found: {missing.resolve()}", err)

    def test_non_executor_modes_reject_executor_flags(self):
        for mode in (
            ["--mark", "r-x", "--outcome", "kept"],
            ["--orchestrator-usage", "--task", "t", "--tokens-in", "1", "--tokens-out", "1"],
        ):
            with tempfile.TemporaryDirectory() as tmp:
                log = Path(tmp) / "runs.jsonl"
                for flag, value in (("--add-dir", tmp), ("--allow-tools", "Read")):
                    with self.subTest(mode=mode[0], flag=flag):
                        rc, _, err = self._run_main([*mode, flag, value, "--log", str(log)])
                        self.assertEqual(rc, 2)
                        self.assertIn(flag, err)
                        self.assertFalse(log.exists())

    def test_mark_and_orchestrator_usage_are_mutually_exclusive(self):
        rc, _, _ = self._run_main(["--mark", "r-x", "--orchestrator-usage"])
        self.assertEqual(rc, 2)

    def test_add_dir_rejected_by_codex_resume(self):
        with self.assertRaisesRegex(ValueError, "--add-dir is not supported by codex exec resume"):
            run_task.build_cmd("codex", "test", "low", "prompt", "thread-1", Path("."), add_dirs=["extra"])

    def test_allow_tools_rejected_by_non_claude_harnesses(self):
        for agent in ("codex", "agy"):
            with self.subTest(agent=agent), mock.patch.object(run_task, "_execute_cli") as execute:
                rc, _, err = self._run_main([
                    "--task", "t-001", "--step", "impl", "--task-type", "code",
                    "--agent", agent, "--model", "test", "--effort", "low", "--allow-tools", "Read",
                ])
                self.assertEqual(rc, 2)
                self.assertIn(f"--allow-tools is not supported by {agent}", err)
                execute.assert_not_called()

    def test_orchestrator_usage_appends_record(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "runs.jsonl"
            workflow = Path(tmp) / "WORKFLOW.md"
            workflow.write_text("workflow_version: 3\n", encoding="utf-8")
            run_task.append_record(log, {"type": "run"})
            with mock.patch.object(run_task, "_utc_now", return_value="2026-12-17T00:00:00Z"):
                rc, _, err = self._run_main([
                    "--orchestrator-usage", "--task", "t-001", "--tokens-in", "123", "--tokens-out", "0",
                    "--model", "agy", "--note", "Task finished.", "--workflow", str(workflow), "--log", str(log),
                ])
            self.assertEqual(rc, 0, err)
            self.assertEqual([json.loads(line) for line in log.read_text().splitlines()], [
                {"type": "run"},
                {
                    "type": "orchestrator_usage", "ts": "2026-12-17T00:00:00Z", "workflow_version": "3",
                    "task_id": "t-001", "role": "orchestrator", "model": "agy",
                    "tokens_in": 123, "tokens_out": 0, "note": "Task finished.",
                },
            ])

    def test_orchestrator_usage_rejects_invalid_arguments(self):
        for flag, value in (
            ("--task", None), ("--task", " "),
            ("--tokens-in", None), ("--tokens-out", None),
            ("--tokens-in", "-1"), ("--tokens-out", "-1"),
            ("--tokens-in", "1.5"), ("--tokens-out", "abc"),
        ):
            with self.subTest(flag=flag, value=value), tempfile.TemporaryDirectory() as tmp:
                log = Path(tmp) / "runs.jsonl"
                args = {"--task": "t-001", "--tokens-in": "10", "--tokens-out": "20"}
                args[flag] = value
                argv = ["--orchestrator-usage", "--log", str(log)]
                for name, argument in args.items():
                    if argument is not None:
                        argv.extend([name, argument])
                rc, _, err = self._run_main(argv)
                self.assertEqual(rc, 2)
                self.assertIn(flag, err)
                self.assertFalse(log.exists())

    def test_workflow_document_size_ratchets(self):
        root = Path(__file__).resolve().parents[2]
        self.assertLessEqual((root / "AGENTS.md").stat().st_size, 8192)
        rules = run_task.read_standing_rules(root / "WORKFLOW.md")
        self.assertTrue(rules)
        self.assertLessEqual(sum(line.startswith("- ") for line in rules.splitlines()), 25)

    def test_main_writes_one_record_and_output_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, bin_dir, argv_log = self._setup_env(tmp)
            fixture = self.FIXTURES / "claude.json"
            self._make_fake_cli(
                bin_dir,
                "claude",
                f'echo "$*" >> "{argv_log}"\ncat "{fixture}"\n',
            )
            rc, out, _ = self._run_main(
                [
                    "--task", "t-001",
                    "--step", "impl",
                    "--task-type", "code",
                    "--agent", "claude",
                    "--model", "haiku",
                    "--effort", "low",
                    "--worktree", str(root),
                    "--tasks-dir", str(tasks_dir),
                    "--log", str(log),
                    "--lock-file", str(lock_file),
                    "--workflow", str(workflow),
                ],
                bin_dir=bin_dir,
            )

            self.assertEqual(rc, 0)
            lines = [json.loads(l) for l in log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(len(lines), 1)
            rec = lines[0]
            self.assertEqual(out.strip(), rec["run_id"])
            self.assertEqual(rec["type"], "run")
            self.assertEqual(rec["agent"], "claude")
            self.assertEqual(rec["tokens_in"], 2 + 23699 + 11370)
            self.assertEqual(rec["tokens_out"], 4)
            self.assertEqual(rec["session_mode"], "new")
            self.assertEqual(rec["workflow_version"], "1")
            self.assertEqual(rec["exit"], 0)
            out_file = tasks_dir / "t-001" / f"{rec['run_id']}.out"
            self.assertTrue(out_file.is_file())
            self.assertEqual(out_file.read_text(encoding="utf-8"), fixture.read_text(encoding="utf-8"))
            expected_result_path = (tasks_dir / "t-001" / "result.md").resolve()
            self.assertIn(f"Write your result note to {expected_result_path}.", argv_log.read_text(encoding="utf-8"))

    def test_main_reuse_runs_compact_first_and_logs_compact(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, bin_dir, argv_log = self._setup_env(tmp)
            prev_task_dir = tasks_dir / "t-prev"
            prev_task_dir.mkdir()
            (prev_task_dir / "result.md").write_text("PREV_NOTE_SENTINEL Did prior task.\n", encoding="utf-8")
            prior_rec = run_task.build_record(
                task_id="t-prev",
                step="impl",
                task_type="code",
                agent="claude",
                model="haiku",
                effort="low",
                session_id="11111111-1111-4111-8111-111111111111",
                session_mode="new",
                usage={"tokens_in": 100, "tokens_out": 20, "cost": 0.002},
                wall_s=1.0,
                exit=0,
                workflow_version="1",
            )
            run_task.append_record(log, prior_rec)

            fixture = self.FIXTURES / "claude.json"
            self._make_fake_cli(
                bin_dir,
                "claude",
                f'printf "%s\\n" "$*" >> "{argv_log}"\ncat "{fixture}"\n',
            )
            rc, out, _ = self._run_main(
                [
                    "--task", "t-001",
                    "--step", "fix",
                    "--task-type", "code",
                    "--agent", "claude",
                    "--model", "haiku",
                    "--effort", "low",
                    "--session", "reuse:11111111-1111-4111-8111-111111111111",
                    "--worktree", str(root),
                    "--tasks-dir", str(tasks_dir),
                    "--log", str(log),
                    "--lock-file", str(lock_file),
                    "--workflow", str(workflow),
                ],
                bin_dir=bin_dir,
            )

            self.assertEqual(rc, 0)
            calls = argv_log.read_text(encoding="utf-8").splitlines()
            self.assertGreaterEqual(len(calls), 2)
            self.assertIn("--resume 11111111-1111-4111-8111-111111111111 /compact", calls[0])
            self.assertIn("--resume 11111111-1111-4111-8111-111111111111", calls[1])
            self.assertIn("PREV_NOTE_SENTINEL", "\n".join(calls[1:]))

            lines = [json.loads(l) for l in log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(len(lines), 3)
            compact_rec, main_rec = lines[1], lines[2]
            self.assertEqual(compact_rec["step"], "fix:compact")
            self.assertAlmostEqual(compact_rec["cost"], 0.0048557 - 0.002)
            self.assertEqual(main_rec["step"], "fix")
            self.assertAlmostEqual(main_rec["cost"], 0.0)
            self.assertEqual(out.strip(), main_rec["run_id"])

    def test_main_reuse_agy_subtracts_cumulative_tokens(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, bin_dir, _ = self._setup_env(tmp)
            (tasks_dir / "t-001" / "result.md").write_text("Note.\n", encoding="utf-8")
            prior = run_task.build_record(
                task_id="t-001",
                step="impl",
                task_type="code",
                agent="agy",
                model="gemini-4-carbon-low",
                effort="low",
                session_id="44444444-4444-4444-8444-444444444444",
                session_mode="new",
                usage={"tokens_in": 10000, "tokens_out": 1, "cost": None},
                wall_s=1.0,
                exit=0,
                workflow_version="1",
            )
            run_task.append_record(log, prior)
            fixture = self.FIXTURES / "agy.json"
            self._make_fake_cli(bin_dir, "agy", f'cat "{fixture}"\n')

            rc, _, _ = self._run_main(
                [
                    "--task", "t-001",
                    "--step", "fix",
                    "--task-type", "code",
                    "--agent", "agy",
                    "--model", "gemini-4-carbon-low",
                    "--effort", "low",
                    "--session", "reuse:44444444-4444-4444-8444-444444444444",
                    "--worktree", str(root),
                    "--tasks-dir", str(tasks_dir),
                    "--log", str(log),
                    "--lock-file", str(lock_file),
                    "--workflow", str(workflow),
                ],
                bin_dir=bin_dir,
            )

            self.assertEqual(rc, 0)
            lines = [json.loads(l) for l in log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(len(lines), 3)
            self.assertEqual(lines[1]["tokens_in"], 3100)
            self.assertEqual(lines[1]["tokens_out"], 1)
            self.assertEqual(lines[2]["tokens_in"], 0)
            self.assertEqual(lines[2]["tokens_out"], 0)

    def test_main_reuse_fallback_when_no_compact(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, bin_dir, argv_log = self._setup_env(tmp)
            (tasks_dir / "t-001" / "result.md").write_text("PREV_NOTE_SENTINEL Done.\n", encoding="utf-8")
            fixture = self.FIXTURES / "codex.jsonl"
            self._make_fake_cli(
                bin_dir,
                "codex",
                f'printf "%s\\n" "$*" >> "{argv_log}"\ncat "{fixture}"\n',
            )
            rc, _, _ = self._run_main(
                [
                    "--task", "t-001",
                    "--step", "fix",
                    "--task-type", "code",
                    "--agent", "codex",
                    "--model", "gpt-6.2-sol",
                    "--effort", "low",
                    "--session", "reuse:thread-999",
                    "--worktree", str(root),
                    "--tasks-dir", str(tasks_dir),
                    "--log", str(log),
                    "--lock-file", str(lock_file),
                    "--workflow", str(workflow),
                ],
                bin_dir=bin_dir,
            )

            self.assertEqual(rc, 0)
            calls_text = argv_log.read_text(encoding="utf-8")
            self.assertNotIn("resume", calls_text)
            self.assertIn("Previous result note:", calls_text)
            self.assertIn("PREV_NOTE_SENTINEL", calls_text)
            lines = [json.loads(l) for l in log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(lines[0]["session_mode"], "reuse-fallback")

    def test_main_codex_sandbox_policy(self):
        for session in ("new", "reuse:thread-999"):
            for flags, policy in (([], "workspace-write"), (["--no-sandbox"], "danger-full-access")):
                with self.subTest(session=session, flags=flags), tempfile.TemporaryDirectory() as tmp:
                    root, tasks_dir, workflow, log, lock_file, bin_dir, argv_log = self._setup_env(tmp)
                    (tasks_dir / "t-001" / "result.md").write_text("Done.\n", encoding="utf-8")
                    fixture = self.FIXTURES / "codex.jsonl"
                    self._make_fake_cli(bin_dir, "codex", f'printf "%s\\n" "$@" > "{argv_log}"\ncat "{fixture}"\n')
                    rc, _, _ = self._run_main(
                        [
                            "--task", "t-001",
                            "--step", "fix",
                            "--task-type", "code",
                            "--agent", "codex",
                            "--model", "gpt-6.2-sol",
                            "--effort", "low",
                            "--session", session,
                            "--worktree", str(root),
                            "--tasks-dir", str(tasks_dir),
                            "--log", str(log),
                            "--lock-file", str(lock_file),
                            "--workflow", str(workflow),
                            *flags,
                        ],
                        bin_dir=bin_dir,
                    )
                    self.assertEqual(rc, 0)
                    args = argv_log.read_text(encoding="utf-8").splitlines()
                    self.assertEqual(args.count("-s"), 1)
                    self.assertEqual(args[args.index("-s") + 1], policy)

    def test_main_reuse_fallback_requires_note(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, bin_dir, argv_log = self._setup_env(tmp)
            fixture = self.FIXTURES / "codex.jsonl"
            self._make_fake_cli(bin_dir, "codex", f'touch "{argv_log}"\ncat "{fixture}"\n')
            rc, _, err = self._run_main(
                [
                    "--task", "t-001",
                    "--step", "fix",
                    "--task-type", "code",
                    "--agent", "codex",
                    "--model", "gpt-6.2-sol",
                    "--effort", "low",
                    "--session", "reuse:thread-999",
                    "--worktree", str(root),
                    "--tasks-dir", str(tasks_dir),
                    "--log", str(log),
                    "--lock-file", str(lock_file),
                    "--workflow", str(workflow),
                ],
                bin_dir=bin_dir,
            )
            self.assertEqual(rc, 2)
            self.assertIn("result.md", err)
            self.assertFalse(argv_log.exists())

    def test_lock_timeout_exits_75(self):
        import fcntl

        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, bin_dir, argv_log = self._setup_env(tmp)
            fixture = self.FIXTURES / "claude.json"
            self._make_fake_cli(bin_dir, "claude", f'touch "{argv_log}"\ncat "{fixture}"\n')
            lock_fd = os.open(str(lock_file), os.O_RDWR | os.O_CREAT, 0o644)
            try:
                fcntl.flock(lock_fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                os.write(lock_fd, b"99999 other-task\n")
                rc, _, err = self._run_main(
                    [
                        "--task", "t-001",
                        "--step", "bench",
                        "--task-type", "bench",
                        "--agent", "claude",
                        "--model", "haiku",
                        "--effort", "low",
                        "--needs-lock",
                        "--lock-timeout", "0.2",
                        "--worktree", str(root),
                        "--tasks-dir", str(tasks_dir),
                        "--log", str(log),
                        "--lock-file", str(lock_file),
                        "--workflow", str(workflow),
                    ],
                    bin_dir=bin_dir,
                )
            finally:
                fcntl.flock(lock_fd, fcntl.LOCK_UN)
                os.close(lock_fd)

            self.assertEqual(rc, 75)
            self.assertIn("99999 other-task", err)
            self.assertFalse(argv_log.exists())

    def test_mark_unknown_exits_2(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "runs.jsonl"
            rc, _, err = self._run_main(["--mark", "r-000000000000", "--outcome", "kept", "--log", str(log)])
            self.assertEqual(rc, 2)
            self.assertIn("unknown run_id", err)
            self.assertFalse(log.exists())

    def test_bad_worktree_exits_2(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, _, _ = self._setup_env(tmp)
            rc, _, err = self._run_main(
                [
                    "--task", "t-001",
                    "--step", "impl",
                    "--task-type", "code",
                    "--agent", "claude",
                    "--model", "haiku",
                    "--effort", "low",
                    "--worktree", str(root / "does-not-exist"),
                    "--tasks-dir", str(tasks_dir),
                    "--log", str(log),
                    "--lock-file", str(lock_file),
                    "--workflow", str(workflow),
                ]
            )
            self.assertEqual(rc, 2)
            self.assertIn("worktree", err.lower())
            self.assertFalse(log.exists())

    def test_resolve_workflow_ignores_worktree_copy(self):
        with tempfile.TemporaryDirectory() as tmp:
            wt = Path(tmp)
            (wt / "WORKFLOW.md").write_text("workflow_version: 999\n", encoding="utf-8")
            resolved = run_task._resolve_workflow_path(None, wt)
            self.assertNotEqual(resolved.resolve(), (wt / "WORKFLOW.md").resolve())

    def test_missing_binary_exits_127_with_record(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, empty_bin, _ = self._setup_env(tmp)
            old_path = os.environ.get("PATH")
            os.environ["PATH"] = str(empty_bin)
            out_buf, err_buf = io.StringIO(), io.StringIO()
            try:
                with redirect_stdout(out_buf), redirect_stderr(err_buf):
                    rc = run_task.main(
                        [
                            "--task", "t-001",
                            "--step", "impl",
                            "--task-type", "code",
                            "--agent", "claude",
                            "--model", "haiku",
                            "--effort", "low",
                            "--worktree", str(root),
                            "--tasks-dir", str(tasks_dir),
                            "--log", str(log),
                            "--lock-file", str(lock_file),
                            "--workflow", str(workflow),
                        ]
                    )
            finally:
                if old_path is None:
                    os.environ.pop("PATH", None)
                else:
                    os.environ["PATH"] = old_path

            self.assertEqual(rc, 127)
            lines = [json.loads(l) for l in log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(len(lines), 1)
            self.assertEqual(lines[0]["exit"], 127)

    def test_signal_exit_normalized_and_timeout_exits_124(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, bin_dir, _ = self._setup_env(tmp)
            with mock.patch.object(run_task, "_headless_lldb_guard", side_effect=lambda: contextlib.nullcontext(dict(os.environ))), \
                    mock.patch.object(run_task, "build_cmd", return_value=["/bin/sh", "-c", "kill -9 $$"]):
                rc, _, _ = self._run_main(
                    [
                        "--task", "t-001",
                        "--step", "sig",
                        "--task-type", "code",
                        "--agent", "claude",
                        "--model", "haiku",
                        "--effort", "low",
                        "--worktree", str(root),
                        "--tasks-dir", str(tasks_dir),
                        "--log", str(log),
                        "--lock-file", str(lock_file),
                        "--workflow", str(workflow),
                    ],
                    bin_dir=bin_dir,
                )
            self.assertEqual(rc, 137)

            self._make_fake_cli(bin_dir, "claude", "sleep 2\n")
            rc2, _, _ = self._run_main(
                [
                    "--task", "t-001",
                    "--step", "wall",
                    "--task-type", "code",
                    "--agent", "claude",
                    "--model", "haiku",
                    "--effort", "low",
                    "--max-wall", "0.1",
                    "--worktree", str(root),
                    "--tasks-dir", str(tasks_dir),
                    "--log", str(log),
                    "--lock-file", str(lock_file),
                    "--workflow", str(workflow),
                ],
                bin_dir=bin_dir,
            )
            self.assertEqual(rc2, 124)
            lines = [json.loads(l) for l in log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(lines[0]["exit"], 137)
            self.assertEqual(lines[1]["exit"], 124)

    def test_log_has_no_prompt_text(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, bin_dir, _ = self._setup_env(tmp)
            fixture = self.FIXTURES / "claude.json"
            self._make_fake_cli(bin_dir, "claude", f'cat "{fixture}"\n')
            rc, _, _ = self._run_main(
                [
                    "--task", "t-001",
                    "--step", "impl",
                    "--task-type", "code",
                    "--agent", "claude",
                    "--model", "haiku",
                    "--effort", "low",
                    "--worktree", str(root),
                    "--tasks-dir", str(tasks_dir),
                    "--log", str(log),
                    "--lock-file", str(lock_file),
                    "--workflow", str(workflow),
                ],
                bin_dir=bin_dir,
            )

            self.assertEqual(rc, 0)
            log_text = log.read_text(encoding="utf-8")
            self.assertNotIn("UNIQUE_TASK_SENTINEL", log_text)
            self.assertNotIn("MotorStormRecomp", log_text)

    def test_main_limit_hit_and_nonzero_exit(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, bin_dir, _ = self._setup_env(tmp)
            self._make_fake_cli(
                bin_dir,
                "claude",
                'echo \'{"type":"result","is_error":true,"subtype":"error","api_error_status":429,"result":"You hit your usage limit"}\'\nexit 3\n',
            )
            rc, _, _ = self._run_main(
                [
                    "--task", "t-001",
                    "--step", "impl",
                    "--task-type", "code",
                    "--agent", "claude",
                    "--model", "haiku",
                    "--effort", "low",
                    "--worktree", str(root),
                    "--tasks-dir", str(tasks_dir),
                    "--log", str(log),
                    "--lock-file", str(lock_file),
                    "--workflow", str(workflow),
                ],
                bin_dir=bin_dir,
            )

            self.assertEqual(rc, 3)
            lines = [json.loads(l) for l in log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(len(lines), 2)
            self.assertEqual(lines[0]["exit"], 3)
            self.assertEqual(lines[1]["type"], "mark")
            self.assertEqual(lines[1]["outcome"], "limit")
            self.assertEqual(lines[1]["run_id"], lines[0]["run_id"])

    def test_main_garbage_output_no_crash(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, tasks_dir, workflow, log, lock_file, bin_dir, _ = self._setup_env(tmp)
            self._make_fake_cli(bin_dir, "claude", 'echo "not json"\nexit 1\n')
            rc, _, _ = self._run_main(
                [
                    "--task", "t-001",
                    "--step", "impl",
                    "--task-type", "code",
                    "--agent", "claude",
                    "--model", "haiku",
                    "--effort", "low",
                    "--worktree", str(root),
                    "--tasks-dir", str(tasks_dir),
                    "--log", str(log),
                    "--lock-file", str(lock_file),
                    "--workflow", str(workflow),
                ],
                bin_dir=bin_dir,
            )

            self.assertEqual(rc, 1)
            lines = [json.loads(l) for l in log.read_text(encoding="utf-8").splitlines()]
            self.assertEqual(len(lines), 1)
            self.assertIsNone(lines[0]["tokens_in"])
            self.assertIsNone(lines[0]["tokens_out"])
            self.assertIsNone(lines[0]["cost"])
            self.assertEqual(lines[0]["exit"], 1)

    def test_workflow_standing_rules_block_headless_lldb(self):
        workflow_path = Path(__file__).resolve().parents[2] / "WORKFLOW.md"
        rules = run_task.read_standing_rules(workflow_path)
        self.assertIn("lldb", rules)
        self.assertIn("notifies the user", rules)

    def test_headless_lldb_guard_blocks_when_devtools_disabled(self):
        with mock.patch.object(run_task.sys, "platform", "darwin"), \
             mock.patch.object(run_task, "devtools_security_enabled", return_value=False), \
             mock.patch.dict(run_task.os.environ, {}, clear=False):
            run_task.os.environ.pop("RUN_TASK_DISABLE_LLDB_GUARD", None)
            with run_task._headless_lldb_guard({"PATH": "/usr/bin:/bin"}) as guarded_env:
                self.assertIsNotNone(guarded_env)
                res = subprocess.run(["lldb", "--version"], env=guarded_env, capture_output=True, text=True)
                self.assertEqual(res.returncode, 126)
                self.assertIn("BLOCKED: lldb", res.stderr)
                other = subprocess.run(["/usr/bin/true"], env=guarded_env, capture_output=True, text=True)
                self.assertEqual(other.returncode, 0)

        with mock.patch.object(run_task.sys, "platform", "darwin"), \
             mock.patch.object(run_task, "devtools_security_enabled", return_value=True):
            sentinel = {"PATH": "/usr/bin:/bin"}
            with run_task._headless_lldb_guard(sentinel) as unguarded_env:
                self.assertIs(unguarded_env, sentinel)


if __name__ == "__main__":
    unittest.main()
