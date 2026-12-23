#!/usr/bin/env python3
"""run_race.py and wreck_capture.py must not pass caller RSX_/SPU_/SPURS_/CELL_/MOTORSTORM_/PAD_
settings to the game (#160, #162) and must never run on the real ./gamedata (#172)."""
import argparse
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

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
            'PS3_GAMEDATA_ROOT': '/Users/x/real-saves',
            'CELL_SYNC_MUTEX_PARK': '0', 'CELL_SYNC_MUTEX_SPIN': '5',
        }
        env = run_race.child_env(caller, {'MOTORSTORM_LOG': '/out/native.log', 'PS3_MUTE': '1'},
                                 ['RSX_ENGINE_VALUE_FILTER=1', 'SPURS_TARGETED_WAKE=1',
                                  'MOTORSTORM_VBLANK_HZ=240', 'PS3_MUTE=', 'HOME=',
                                  'CELL_SYNC_MUTEX_PARK=1'])
        self.assertEqual(env, {
            'PATH': '/usr/bin', 'DEVELOPER_DIR': '/Xcode',
            'MOTORSTORM_LOG': '/out/native.log',
            'RSX_ENGINE_VALUE_FILTER': '1', 'SPURS_TARGETED_WAKE': '1', 'MOTORSTORM_VBLANK_HZ': '240',
            'CELL_SYNC_MUTEX_PARK': '1',
        })

    def test_config_records_cell_keys(self):
        env = {'PATH': '/usr/bin', 'CELL_SYNC_MUTEX_PARK': '1', 'CELL_SYNC_MUTEX_SPIN': '20000',
               'MOTORSTORM_COUNTING_SPIN': '0'}
        self.assertEqual(run_race.race_config(env), {'CELL_SYNC_MUTEX_PARK': '1', 'CELL_SYNC_MUTEX_SPIN': '20000',
                               'MOTORSTORM_COUNTING_SPIN': '0'})

    def test_bad_extra_env(self):
        for bad in ('NOVALUE', '=1', 'A=\0'):
            with self.subTest(bad=bad), self.assertRaises(SystemExit):
                run_race.child_env({}, {}, [bad])


class IsolateGamedataTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.out = self.root / 'out'
        self.out.mkdir()
        save = self.root / 'gamedata/dev_hdd0/home/00000001/savedata/S/PARAM.SFO'
        save.parent.mkdir(parents=True)
        save.write_bytes(b'seed')
        self.save = save
        patcher = mock.patch.object(run_race, 'ROOT', self.root)
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_copies_seed_into_out(self):
        env = run_race.child_env({'PS3_GAMEDATA_ROOT': str(self.root / 'gamedata')}, {}, [])
        run_race.isolate_gamedata(self.out, env)
        copy = Path(env['PS3_GAMEDATA_ROOT'])
        self.assertEqual(copy, self.out / 'gamedata')
        copied = copy / self.save.relative_to(self.root / 'gamedata')
        self.assertEqual(copied.read_bytes(), b'seed')
        copied.write_bytes(b'game wrote this')
        self.assertEqual(self.save.read_bytes(), b'seed')

    def test_missing_seed_gives_empty_copy(self):
        (self.root / 'empty').mkdir()
        with mock.patch.object(run_race, 'ROOT', self.root / 'empty'):
            env = {}
            run_race.isolate_gamedata(self.out, env)
        self.assertEqual(list(Path(env['PS3_GAMEDATA_ROOT']).iterdir()), [])

    def test_explicit_root_is_kept(self):
        env = run_race.child_env({}, {}, ['PS3_GAMEDATA_ROOT=/elsewhere/copy'])
        run_race.isolate_gamedata(self.out, env)
        self.assertEqual(env['PS3_GAMEDATA_ROOT'], '/elsewhere/copy')
        self.assertFalse((self.out / 'gamedata').exists())

    def test_real_gamedata_is_refused(self):
        for value in (str(self.root / 'gamedata'), 'gamedata', './gamedata/'):
            with self.subTest(value=value), self.assertRaises(SystemExit):
                run_race.isolate_gamedata(self.out, {'PS3_GAMEDATA_ROOT': value})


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
