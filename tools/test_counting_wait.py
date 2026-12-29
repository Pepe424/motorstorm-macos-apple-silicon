#!/usr/bin/env python3
"""Compare actual semaphore bodies and exercise Darwin wake/timeout races."""
import os
from pathlib import Path
import subprocess
import tempfile
import specialize_counting_wait as wait

root = wait.ROOT
os.environ.setdefault('DEVELOPER_DIR', '/Applications/Xcode.app/Contents/Developer')
with tempfile.TemporaryDirectory(prefix='motorstorm-counting-wait-') as folder:
    work = Path(folder)
    source = wait.SOURCE.read_text()
    original = wait.bodies(source)
    generated = wait.generate(source)
    # Use the lifter's actual rotate helper as well as the audited bodies.
    pieces = [source[:source.index('void func_')]]
    for pc, body in original.items():
        start = generated.index('void func_' + pc + '(')
        end = generated.index('\n}', start) + 2
        pieces += [body.replace('func_' + pc, 'reference_' + pc), generated[start:end]]
    (work / 'counting_wait.inc').write_text('\n'.join(pieces))
    sdk = root / 'vendor/ps3recomp'
    for sanitize in ([], ['-fsanitize=thread']):
        common = ['-UNDEBUG', '-fno-strict-aliasing', '-fwrapv', '-mmacosx-version-min=14.4',
                  '-I' + str(sdk / 'include'), *sanitize]
        subprocess.run(['clang', '-O2', '-std=gnu17', *common, '-c',
            str(sdk / 'runtime/spu/spu_coherency.c'), '-o', str(work / 'coherency.o')], check=True)
        subprocess.run(['clang++', '-O3', '-std=c++20', *common,
            '-DPPU_NO_INLINE_LOADS', '-DMOTORSTORM_COUNTING_WAIT_TEST',
            '-I' + str(work), '-I' + str(root / 'port'), '-I' + str(root / 'port/recompiled'),
            '-I' + str(sdk / 'runtime/ppu'), str(root / 'port/tests/test_counting_wait.cpp'),
            str(work / 'coherency.o'), '-o', str(work / 'test')], check=True)
        for ulock in ('0', '1'):
            print('SPU_HOST_WAIT_ULOCK=' + ulock, *sanitize, flush=True)
            subprocess.run([str(work / 'test')], check=True, timeout=60,
                           env=dict(os.environ, SPU_HOST_WAIT_ULOCK=ulock))
