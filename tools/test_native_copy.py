#!/usr/bin/env python3
"""Differential test of the native func_00D18624 copy against the lifted body.

Real production memory helpers, all source/destination alignments, lengths
around the 16-byte block size, overlapping ranges (lifted fallback) and dirty
GPU pages against the real guest_read_sync.c. Compares all guest memory, r3,
every non-volatile register and the resulting dirty lines, and checks that a
copy onto a push-tracked page waits for the push lock.
Also checks the build pass guard. Host timings are not race FPS.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import patch_native_copy as patcher
import specialize_ppu_locals as p


def main():
    os.environ.setdefault('DEVELOPER_DIR', '/Applications/Xcode.app/Contents/Developer')
    lift = p.ROOT / 'port/recompiled/ppu_recomp_091.cpp'
    if not lift.exists():
        print(f'SKIP: no local lift ({lift.relative_to(p.ROOT)})')
        return
    source = lift.read_text()
    # The build pass must accept the pinned body and reject a changed one.
    assert 'ms_lifted_00D18624' in patcher.patch(source, source)
    try:
        patcher.patch(source.replace(p.body(source, '00D18624'), '        return;\n'), source)
    except ValueError:
        pass
    else:
        raise AssertionError('Changed lifted body accepted')
    with tempfile.TemporaryDirectory(prefix='motorstorm-native-copy-') as folder:
        work = Path(folder)
        (work / 'copy.inc').write_text(
            source[:p.FUNCTION.search(source).start()]
            + '\n#include "ppu_native_copy.h"\n'
            + 'static __attribute__((noinline)) void reference_copy(ppu_context* ctx) {\n'
            + p.body(source, '00D18624') + '}\n'
            + 'static __attribute__((noinline)) void candidate_copy(ppu_context* ctx) {\n'
            + '    if (!ms_native_copy_00D18624(ctx)) reference_copy(ctx);\n}\n')
        command = ['clang++', '-O2', '-std=gnu++20', '-fno-strict-aliasing', '-fwrapv',
                   '-ffp-contract=off', '-UNDEBUG', '-w']
        for include in (work, p.ROOT / 'port/recompiled', p.ROOT / 'port',
                        p.ROOT / 'vendor/ps3recomp/runtime/ppu', p.ROOT / 'vendor/ps3recomp/include'):
            command.append('-I' + str(include))
        binary = work / 'test'
        sync = work / 'guest_read_sync.o'
        subprocess.run(['clang', '-O2', '-c', str(p.ROOT / 'vendor/ps3recomp/runtime/memory/guest_read_sync.c'),
                        '-o', str(sync)], check=True)
        subprocess.run([*command, str(p.ROOT / 'port/tests/test_native_copy.cpp'), str(sync), '-o', str(binary)],
                       check=True)
        subprocess.run([str(binary)], check=True)
    print('PASS build-pass guard')


if __name__ == '__main__':
    main()
