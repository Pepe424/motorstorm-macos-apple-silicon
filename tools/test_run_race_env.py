#!/usr/bin/env python3
"""run_race.py and wreck_capture.py must not pass caller RSX_/SPU_/SPURS_/MOTORSTORM_/PAD_
settings to the game (#160, #162)."""
import argparse
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent / 'perf'))
import run_race  # noqa: E402
import wreck_capture  # noqa: E402


class RunRaceEnvTest(unittest.TestCase):
    def test_caller_env_is_scrubbed(self):
        caller = {
            'PATH': '/usr/bin', 'HOME': '/Users/x', 'DEVELOPER_DIR': '/Xcode',
            'MOTORSTORM_BIN': '/other/MotorStormRecomp', 'MOTORSTORM_JOB_EVENT_WAIT': '1',
            'RSX_METAL_ASYNC_ENCODE': '0', 'SPURS_TARGETED_WAKE': '0', 'SPU_TRACE': '1',
            'PS3_FTRACE': 'x', 'PS3_FTRACE_MIN_US': '0', 'PS3_WORKER_QOS_CRITICAL': 'all',
            'PAD_SCRIPT_STOP_FILE': '/tmp/stop', 'PAD_AUTOPRESS': '1',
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
        for bad in ('NOVALUE', '=1', 'A=\0'):
            with self.subTest(bad=bad), self.assertRaises(SystemExit):
                run_race.child_env({}, {}, [bad])


class WreckCaptureEnvTest(unittest.TestCase):
    CALLER = {
        'PATH': '/usr/bin', 'MOTORSTORM_BIN': '/other/MotorStormRecomp',
        'MOTORSTORM_JOB_EVENT_WAIT': '1', 'MOTORSTORM_FRAME_VBLANKS': '1',
        'RSX_METAL_ASYNC_ENCODE': '0', 'SPURS_TARGETED_WAKE': '0', 'SPU_TRACE': '1',
        'PAD_CLOCK': '1', 'PAD_SCRIPT_STOP_FILE': '/tmp/stop', 'PS3_FTRACE_TRIGGER': 'x',
        'PS3RECOMP_METAL_FRAME_DUMP_AFTER': '9', 'PS3RECOMP_METAL_BACKGROUND': 'min',
    }

    def env(self, extra=(), minimized=False):
        args = argparse.Namespace(binary=Path('/bin/game'), hz=None, every=6, res_scale=1.5,
                                  extra_env=list(extra), minimized=minimized)
        return wreck_capture.launch_env(self.CALLER, args, Path('/o/pad.txt'),
                                        Path('/o/current.ppm'), Path('/o/native.log'))

    def test_caller_env_is_scrubbed(self):
        self.assertEqual(self.env(), {
            'PATH': '/usr/bin', 'MOTORSTORM_BIN': '/bin/game', 'MOTORSTORM_LOG': '/o/native.log',
            'MOTORSTORM_VBLANK_HZ': '119.88', 'MOTORSTORM_FRAME_VBLANKS': '2',
            'PAD_FILE': '/o/pad.txt', 'PAD_SCRIPT': wreck_capture.MENU_SCRIPT,
            'PS3RECOMP_METAL_FRAME_DUMP': '/o/current.ppm', 'PS3RECOMP_METAL_FRAME_DUMP_EVERY': '6',
            'PS3RECOMP_METAL_RES_SCALE': '1.5', 'PS3RECOMP_METAL_FPS': '1', 'PS3_MUTE': '1',
        })

    def test_extra_env_and_owned_keys(self):
        env = self.env(['SPURS_TARGETED_WAKE=1', 'PS3_MUTE=', 'PS3RECOMP_METAL_BACKGROUND=1',
                        'PS3RECOMP_METAL_FRAME_DUMP_AFTER=5'], minimized=True)
        self.assertEqual(env['SPURS_TARGETED_WAKE'], '1')
        self.assertNotIn('PS3_MUTE', env)
        self.assertNotIn('PS3RECOMP_METAL_FRAME_DUMP_AFTER', env)
        self.assertEqual(env['PS3RECOMP_METAL_BACKGROUND'], 'min')


if __name__ == '__main__':
    unittest.main()
