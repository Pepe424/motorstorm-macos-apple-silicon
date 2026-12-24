#!/usr/bin/env python3
"""Bench harness fails closed (#138, #199, #210): game guard, truncated windows, early exits,
bench.sh exit status and multi_race.py --help."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

PERF = Path(__file__).resolve().parent / 'perf'
sys.path.insert(0, str(PERF))
import run_race  # noqa: E402

NEW = ('[RSX FPS] display=0.00 guest={g:.2f} avg_ms=10.70 p95_ms=12.10 max_ms=19.80 age_s=0.00 '
       'guest_avg_ms=10.70 guest_p95_ms=12.10 guest_max_ms=19.80\n')
OLD = '[RSX FPS] display=0.00 guest={g:.2f} avg_ms=0.00 p95_ms=0.00 max_ms=0.00 age_s=0.00\n'


def log(rows, line=NEW):
    return ''.join('[other] noise\n' + line.format(g=90 + i) for i in range(rows))


class GameGuardTest(unittest.TestCase):
    PS = '\n'.join([
        '  101 /Users/u/Developer/motorstorm-worktrees/macos/build/game/MotorStormRecomp',
        '  102 /Users/u/Developer/motorstorm-work/bench/wavec-bins/MotorStormRecomp-harness',
        '  103 /Users/u/My Bench/bins/MotorStormRecomp-171',
        '  104 /bin/zsh',
        '  105 /usr/bin/python3',
        '  106 /Users/u/tools/MotorStormRecompile',
        '  107 /Users/u/MotorStormRecomp-dir/sh',
        '  108 MotorStormRecomp',
        '',
    ])

    def test_matches_game_and_staged_variants_only(self):
        self.assertEqual([pid for pid, _ in run_race.running_games(self.PS)], [101, 102, 103, 108])

    def test_require_no_game(self):
        ok = subprocess.CompletedProcess([], 0, '  1 /sbin/launchd\n  2 /bin/zsh\n', '')
        with mock.patch.object(run_race.subprocess, 'run', return_value=ok):
            run_race.require_no_game()
        busy = subprocess.CompletedProcess([], 0, self.PS, '')
        with mock.patch.object(run_race.subprocess, 'run', return_value=busy), \
                self.assertRaisesRegex(SystemExit, 'already running.*MotorStormRecomp-harness'):
            run_race.require_no_game()
        broken = subprocess.CompletedProcess([], 1, '', 'ps: error')
        with mock.patch.object(run_race.subprocess, 'run', return_value=broken), \
                self.assertRaisesRegex(SystemExit, 'Cannot list processes'):
            run_race.require_no_game()


class SampleWindowTest(unittest.TestCase):
    def test_full_window_drops_edge_buckets(self):
        rows = run_race.window_samples(log(21), 20)
        self.assertEqual(len(rows), 19)
        self.assertEqual(rows[0], (0.0, 91.0, 10.7, 12.1, 19.8, 10.7, 12.1, 19.8))

    def test_truncated_log_with_valid_samples_fails(self):
        with self.assertRaisesRegex(RuntimeError, r'Incomplete sample window: 10 .* need 17'):
            run_race.window_samples(log(12), 20)
        with self.assertRaisesRegex(RuntimeError, 'Incomplete sample window: 0'):
            run_race.window_samples('', 20)

    def test_old_binary_rows_have_no_guest_ms(self):
        rows = run_race.window_samples(log(21, OLD), 20)
        self.assertEqual(rows[0][5:], (None, None, None))


class WindowEndTest(unittest.TestCase):
    def test_complete_window(self):
        run_race.check_window(None, 20.01, 20)

    def test_early_game_exit(self):
        with self.assertRaisesRegex(RuntimeError, 'Game exited with code 0 after 7.5 s'):
            run_race.check_window(0, 7.5, 20)

    def test_driver_nonzero_exit(self):
        # The launch script (sh tools/play-1080p60.command, exec'd into the game) failing.
        with self.assertRaisesRegex(RuntimeError, 'code 1'):
            run_race.check_window(1, 20.5, 20)
        with self.assertRaisesRegex(RuntimeError, 'code -9'):
            run_race.check_window(-9, 3.0, 20)

    def test_short_window(self):
        with self.assertRaisesRegex(RuntimeError, 'ran 12.0 s of 20 s'):
            run_race.check_window(None, 12.0, 20)


class ScriptExitTest(unittest.TestCase):
    def test_bench_sh_propagates_run_race_failure(self):
        with tempfile.TemporaryDirectory(prefix='bench-rc-') as tmp:
            shim = Path(tmp) / 'bin'
            shim.mkdir()
            (shim / 'python3').write_text('#!/bin/sh\necho "RuntimeError: Car faces the wrong way"\nexit 3\n')
            (shim / 'python3').chmod(0o755)
            env = dict(os.environ, PATH=f'{shim}:{os.environ["PATH"]}', PERF_OUT=str(Path(tmp) / 'out'))
            r = subprocess.run(['zsh', str(PERF / 'bench.sh'), 'rc', 'cpu', '/nonexistent/MotorStormRecomp'],
                               env=env, capture_output=True, text=True, timeout=30)
            self.assertEqual(r.returncode, 3, r.stdout + r.stderr)
            self.assertIn('wrong way', r.stdout)

    def test_multi_race_help(self):
        with tempfile.TemporaryDirectory(prefix='multi-help-') as tmp:
            for flag in ('--help', '-h'):
                r = subprocess.run([sys.executable, str(PERF / 'multi_race.py'), flag], cwd=tmp,
                                   capture_output=True, text=True, timeout=30)
                self.assertEqual(r.returncode, 0, r.stderr)
                self.assertIn('usage:', r.stdout)
            self.assertEqual(os.listdir(tmp), [])
            r = subprocess.run([sys.executable, str(PERF / 'multi_race.py')], cwd=tmp,
                               capture_output=True, text=True, timeout=30)
            self.assertEqual(r.returncode, 2)
            self.assertEqual(os.listdir(tmp), [])


if __name__ == '__main__':
    unittest.main()
