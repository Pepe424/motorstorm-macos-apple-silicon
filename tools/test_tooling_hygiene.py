#!/usr/bin/env python3
"""Exercise tooling without a game binary, retail lift, or CMake build."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from unittest.mock import patch

import lift_motorstorm_jobs

ROOT = Path(__file__).resolve().parents[1]


def main():
    with tempfile.TemporaryDirectory(prefix='tooling-hygiene-', dir=ROOT) as folder:
        root = Path(folder)
        tools = root / 'tools'
        port = root / 'port'
        tools.mkdir()
        port.mkdir()
        for name in ('play-1080p60.command', 'test_ppu_locals.py',
                     'specialize_ppu_locals.py', 'build_macos_1080p60.sh',
                     'macos_runtime_options.cmake', 'lift_motorstorm_jobs.py',
                     'lift_motorstorm_audio.py', 'lift_policy.py'):
            shutil.copyfile(ROOT / 'tools' / name, tools / name)

        (tools / 'third_party').symlink_to(ROOT / 'tools/third_party', target_is_directory=True)
        stub = root / 'launch-stub'
        stub.write_text('#!/bin/sh\nprintf "<%s>\\n" "$MOTORSTORM_NATIVE_JOBS"\n')
        stub.chmod(0o755)
        env = dict(os.environ, MOTORSTORM_BIN=str(stub),
                   MOTORSTORM_LOG=str(root / 'launch.log'))

        def run(*args, **overrides):
            return subprocess.run(args, cwd=root, env=dict(env, **overrides),
                                  capture_output=True, text=True, timeout=30)

        manifest = port / 'macos-launch.json'
        for invalid in (None, '', '{"VALID":"value","INVALID":null}'):
            if invalid is not None:
                manifest.write_text(invalid)
            result = run('sh', 'tools/play-1080p60.command')
            assert result.returncode and 'could not load port/macos-launch.json' in result.stderr, result
            assert not (root / 'launch.log').exists()
        print('PASS #222 launcher rejects missing and invalid defaults')

        result = run('python3', 'tools/test_ppu_locals.py')
        assert result.returncode == 0 and 'SKIP: no local lift' in result.stdout, result
        lift = port / 'recompiled'
        lift.mkdir()
        result = run('python3', 'tools/test_ppu_locals.py', TMPDIR=folder)
        assert result.returncode and 'FileNotFoundError' in result.stderr, result
        print('PASS #223 missing lift skips and incomplete lift fails')

        (lift / 'ppu_recomp.h').write_text('test preamble\n')
        cmake = root / 'cmake'
        cmake.write_text('#!/bin/sh\nprintf "%s\\n" "$@"\nexit 42\n')
        cmake.chmod(0o755)
        env.update(PATH=f'{root}:{env["PATH"]}', BUILD_DIR=str(root / 'fake-build'))
        for sdk in (root / 'vendor/ps3recomp', root / 'custom sdk', root / 'override'):
            (sdk / 'tools').mkdir(parents=True)
            (sdk / 'tools/ppu_lifter.py').write_text('HEADER_PREAMBLE = "test preamble"\n')
            for name in lift_motorstorm_jobs.SDK_SOURCES:
                (sdk / 'tools' / name).write_text(f'# {sdk.name} {name}\n')
        custom = root / 'custom sdk'
        override = root / 'override'
        spu = port / 'spu'
        spu.mkdir()
        stamp = spu / lift_motorstorm_jobs.STAMP_NAME

        def build(sdk='', extra=''):
            return run('sh', 'tools/build_macos_1080p60.sh', PS3RECOMP_DIR=str(sdk), EXTRA_CMAKE_ARGS=extra)

        def assert_stamp_rejected(result, reason):
            assert result.returncode == 1 and not result.stdout, result
            assert reason in result.stderr and 'python3 tools/lift_motorstorm_jobs.py' in result.stderr, result

        assert_stamp_rejected(build(), lift_motorstorm_jobs.STAMP_NAME)
        with patch.object(lift_motorstorm_jobs, 'ROOT', root):
            for sdk, extra, expected in (
                ('', '', root / 'vendor/ps3recomp'),
                (custom, '', custom),
                (root / 'missing-sdk', f'-DPS3RECOMP_DIR:PATH={override}', override),
            ):
                stamp.write_bytes(lift_motorstorm_jobs.source_fingerprint(expected))
                result = build(sdk, extra)
                arguments = [arg for arg in result.stdout.splitlines() if arg.startswith('-DPS3RECOMP_DIR')]
                assert result.returncode == 42 and arguments[-1].split('=', 1)[1] == str(expected), result
            stamp.write_bytes(lift_motorstorm_jobs.source_fingerprint(root / 'vendor/ps3recomp'))
            assert_stamp_rejected(build(custom), 'source fingerprint mismatch')
            lifter = root / 'vendor/ps3recomp/tools/spu_lifter.py'
            lifter.write_text('# updated lifter\n')
            assert_stamp_rejected(build(), 'source fingerprint mismatch')

            def finish_lift(sdk, output):
                assert sdk == custom and output == spu and not stamp.exists()

            def run_lift(lift):
                with patch.dict(os.environ, PS3RECOMP_DIR=str(custom)), \
                        patch.object(sys, 'argv', ['lift_motorstorm_jobs.py']), \
                        patch.object(lift_motorstorm_jobs, 'lift_spu', lift):
                    lift_motorstorm_jobs.main()

            for error in (subprocess.CalledProcessError(1, ['lifter']), KeyboardInterrupt()):
                run_lift(finish_lift)
                assert build(custom).returncode == 42

                def abort_lift(sdk, output):
                    finish_lift(sdk, output)
                    raise error

                try:
                    run_lift(abort_lift)
                except type(error):
                    assert not stamp.exists()
                    assert_stamp_rejected(build(custom), lift_motorstorm_jobs.STAMP_NAME)
                else:
                    raise AssertionError('Lift unexpectedly succeeded')
        print('PASS #221 SPU stamp rejects missing, stale, failed, and interrupted lifts')
        print('PASS #225 SDK default, environment path, and explicit override')

        source = root / 'registry.c'
        source.write_text(lift_motorstorm_jobs.gate_registration("""#include <stdint.h>
static int calls;
void port_jobmods_register_all(void)
{
    ++calls;
}
int main(int argc, char **argv)
{
    port_jobmods_register_all();
    port_jobmods_register_all();
    return calls != atoi(argv[1]);
}
"""))
        result = run('cc', str(source), '-o', 'registry')
        assert result.returncode == 0, result
        env.pop('MOTORSTORM_NATIVE_JOBS', None)
        for value in (None, '', '0', 'false', 'off', '1'):
            override_env = {} if value is None else {'MOTORSTORM_NATIVE_JOBS': value}
            result = run('./registry', str(int(value == '1')), **override_env)
            assert result.returncode == 0, (value, result)
        manifest.write_text('{"MOTORSTORM_NATIVE_JOBS":"1"}')
        for value in ('', '0', '1'):
            result = run('sh', 'tools/play-1080p60.command', MOTORSTORM_NATIVE_JOBS=value)
            assert result.returncode == 0 and (root / 'launch.log').read_text() == f'<{value}>\n', result
        print('PASS #144 WWS registration requires exactly 1 and runs once')


if __name__ == '__main__':
    main()
