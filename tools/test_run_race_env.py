#!/usr/bin/env python3
"""run_race.py must not pass caller RSX_/SPU_/SPURS_/MOTORSTORM_ settings to the game (#160)."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent / 'perf'))
import run_race  # noqa: E402


class RunRaceEnvTest(unittest.TestCase):
    def test_caller_env_is_scrubbed(self):
        caller = {
            'PATH': '/usr/bin', 'HOME': '/Users/x', 'DEVELOPER_DIR': '/Xcode',
            'MOTORSTORM_BIN': '/other/MotorStormRecomp', 'MOTORSTORM_JOB_EVENT_WAIT': '1',
            'RSX_METAL_ASYNC_ENCODE': '0', 'SPURS_TARGETED_WAKE': '0', 'SPU_TRACE': '1',
            'PS3_FTRACE': 'x', 'PS3_WORKER_QOS_CRITICAL': 'all',
        }
        env = run_race.child_env(caller, {'MOTORSTORM_LOG': '/out/native.log', 'PS3_MUTE': '1'},
                                 ['RSX_ENGINE_VALUE_FILTER=1', 'SPURS_TARGETED_WAKE=1',
                                  'MOTORSTORM_VBLANK_HZ=240', 'PS3_MUTE=', 'HOME='])
        self.assertEqual(env, {
            'PATH': '/usr/bin', 'DEVELOPER_DIR': '/Xcode',
            'MOTORSTORM_LOG': '/out/native.log',
            'RSX_ENGINE_VALUE_FILTER': '1', 'SPURS_TARGETED_WAKE': '1', 'MOTORSTORM_VBLANK_HZ': '240',
        })

    def test_bad_extra_env(self):
        with self.assertRaises(SystemExit):
            run_race.child_env({}, {}, ['NOVALUE'])


if __name__ == '__main__':
    unittest.main()
