#!/usr/bin/env python3
"""run_race.py HUD check: report the race start and reject late starts and WRONG WAY frames (#166)."""
from pathlib import Path
import subprocess
import sys
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent / 'perf'))
import run_race  # noqa: E402

LIMIT = run_race.MAX_RACE_START_S


class VerifyHudTest(unittest.TestCase):
    def test_on_time_race(self):
        # Typical bench.sh run: clock 56.6 s at --start-after 140.
        race_t, start = run_race.verify_hud('00:56.60\nBOOST\nLAP\n1 /15\nPOS\n', 140, LIMIT)
        self.assertEqual(race_t, 56.6)
        self.assertAlmostEqual(start, 83.4)

    def test_late_race_with_readable_hud(self):
        # The #166 run: race clock ~29.95 s at 140 s, i.e. ~27 s late.
        with self.assertRaisesRegex(RuntimeError, r'Race started 110\.0 s after launch, 24\.0 s past'):
            run_race.verify_hud('00:29.95\nBOOST\nLAP\nPOS\n', 140, LIMIT)
        # A looser limit accepts it.
        self.assertEqual(run_race.verify_hud('00:29.95\nBOOST\nLAP\nPOS\n', 140, 120)[0], 29.95)

    def test_wrong_way(self):
        # Exact OCR text of the rejected b-cpu-cand-1 frame.
        label = '29 95:00\nWRONG WAY!\nBOOST\n0 12\nLAP\n15 /15\nPOS\n'
        with self.assertRaisesRegex(RuntimeError, 'wrong way'):
            run_race.verify_hud(label, 140, LIMIT)
        with self.assertRaisesRegex(RuntimeError, r'wrong way \(race clock 56\.6\)'):
            run_race.verify_hud('00:56.60\nWRONG WAY!\nBOOST\nLAP\nPOS\n', 140, LIMIT)

    def test_no_hud(self):
        for label in ('', 'LOADING', '00:56.60\n', 'BOOST LAP POS'):
            with self.subTest(label=label), self.assertRaisesRegex(RuntimeError, 'active racing HUD'):
                run_race.verify_hud(label, 140, LIMIT)

    def test_ocr_misread_clock(self):
        # Full OCR label of the discarded opt-tbdr-pr1 b4kt_off1 run (#119).
        race_t, start = run_race.verify_hud('BOOST\n00:40:48\n0 12\nLAP\n15 15\nPOS\n', 140.0, 110)
        self.assertEqual(race_t, 40.48)
        self.assertAlmostEqual(start, 99.52)

    def test_ocr_dot_for_colon_clock(self):
        # Exact OCR payload where Vision read '.' for ':' between minutes and seconds (#478).
        race_t, start = run_race.verify_hud('BOOST\n00.56.69\n(U)7⅓\nLAP\n15\nPOS\n/15\n', 140.0, LIMIT)
        self.assertEqual(race_t, 56.69)
        self.assertAlmostEqual(start, 83.31)

    def test_ocr_q_for_zero_clock(self):
        # Exact OCR payload where Vision read 'Q' for '0' in the race clock (#481).
        race_t, start = run_race.verify_hud('BOOST\nQ0:56.67\nU 73\nLAP\n15\nPOS\n/15', 140.0, LIMIT)
        self.assertEqual(race_t, 56.67)
        self.assertAlmostEqual(start, 83.33)


class ExtractClockTest(unittest.TestCase):
    def test_misreads(self):
        for text, want in (
            ('O0:29.89', 29.89),
            ('00:40:48', 40.48),
            ('00:56„68', 56.68),
            ('00:41.38', 41.38),
            ('00.56.69', 56.69),
            ('BOOST\nQ0:56.67\nU 73\nLAP\n15\nPOS\n/15', 56.67),
            ('q0.56.67', 56.67),
        ):
            with self.subTest(text=text):
                self.assertAlmostEqual(run_race.extract_clock(text), want)

    def test_not_a_clock(self):
        # LAP counter ('0 /2') read as '0 12' / 'O 72', seconds past 59, and embedded dotted/colon chains (#479, #481).
        for text in (
            '0 12', 'O 72', '00:7O.12', '00.70.12', '100.00.56.69', '00.56.69.123',
            '00:56.69.123', '12:00:56.69', '100.Q0:56.67', 'Q0:56.67.123', '00:56.67.123',
        ):
            with self.subTest(text=text):
                self.assertIsNone(run_race.extract_clock(text))


class StopChildTest(unittest.TestCase):
    def test_exiting_group_answers_eperm(self):
        # #183: the game outlives the grace period, then killpg(SIGKILL) on the exiting group raises EPERM.
        child = mock.Mock(pid=4242)
        child.poll.return_value = None
        child.wait.side_effect = [subprocess.TimeoutExpired('game', 10), 0]
        with mock.patch.object(run_race.os, 'killpg', side_effect=PermissionError) as killpg:
            run_race.stop_child(child)
        self.assertEqual(child.wait.call_count, 2)
        self.assertEqual(killpg.call_count, 2)


class ClockWaitTest(unittest.TestCase):
    def test_wait_until_target(self):
        self.assertAlmostEqual(run_race.clock_wait(36.63, 60), 23.37)
        self.assertAlmostEqual(run_race.clock_wait(56.7, 60), 3.3)

    def test_clock_past_target(self):
        with self.assertRaisesRegex(RuntimeError, 'already past --window-at-clock 60'):
            run_race.clock_wait(61, 60)


if __name__ == '__main__':
    unittest.main()
