#!/usr/bin/env python3
"""Compile and run the e1540 0x4CC4/0x4BE0 differential test and microbenchmark."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

import specialize_e1540_4be0 as spec

ROOT = Path(__file__).resolve().parents[1]


def find_source(spu_dir=None):
    candidates = []
    if spu_dir is not None:
        candidates.append(Path(spu_dir) / spec.MODULE / 'spu_recomp.c')
    candidates.append(ROOT / 'port/spu' / spec.MODULE / 'spu_recomp.c')
    candidates.append(ROOT.parent / 'macos/port/spu' / spec.MODULE / 'spu_recomp.c')
    for path in candidates:
        if path.is_file():
            return path
    raise SystemExit(f'Could not locate {spec.MODULE}/spu_recomp.c; pass --spu-dir')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--spu-dir', type=Path, help='Directory containing lifted SPU modules')
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()

    src_path = find_source(args.spu_dir)
    original = spec.checked_source(src_path)
    changed = spec.generate(original)
    orig_fns = spec.functions(original)
    new_fns = spec.functions(changed)

    # Verify hash guard validates the in-memory source directly, not a separate disk read.
    mutated = original.replace('0x4BE0', '0x4BE4', 1)
    assert mutated != original, 'Expected 0x4BE0 literal in source'
    for kwargs in ({}, {'original_path': src_path}):
        try:
            spec.generate(mutated, **kwargs)
        except ValueError:
            pass
        else:
            raise AssertionError(f'generate() accepted mutated source with kwargs={kwargs}')

    # Verify only 0x4CC4 was touched and its original fallback body is verbatim.
    for pc, before in orig_fns.items():
        if pc == spec.ENTRY_PC:
            assert before[3] in new_fns[pc][3], 'Fallback 0x4CC4 body altered'
        else:
            assert new_fns[pc][0] == before[0], f'Unexpected change in 0x{pc:X}'

    with tempfile.TemporaryDirectory(prefix='motorstorm-e1540-4be0-') as tmp:
        work = Path(tmp)
        inc = (
            f'void {spec.MODULE}_spu_func_00004BE0(spu_context* ctx);\n'
            f'void {spec.MODULE}_spu_func_00004CC4(spu_context* ctx);\n'
            + new_fns[0x4BE0][0] + '\n'
            + new_fns[0x4CC4][0] + '\n'
        )
        (work / 'e1540_4be0.inc').write_text(inc)
        cmd = [
            'clang', '-O2', '-mcpu=apple-m1', '-std=gnu17', '-UNDEBUG',
            '-fno-strict-aliasing', '-fwrapv', '-ffp-contract=off',
            '-DSPU_LS_NEON', '-DSPU_LS_DIAGNOSTICS=0',
            '-DMOTORSTORM_SPU_4BE0_TEST', '-DMOTORSTORM_SPU_THREAD_RTZ',
            '-include', str(ROOT / 'port/spu_thread_rtz.h'),
            '-include', str(ROOT / 'port/spu_shufb_neon.h'),
            '-I' + str(work),
            '-I' + str(ROOT / 'port'),
            '-I' + str(ROOT / 'vendor/ps3recomp/runtime/spu'),
            '-I' + str(ROOT / 'vendor/ps3recomp/include'),
            str(ROOT / 'port/tests/test_spu_e1540_4be0.c'),
            str(ROOT / 'port/spu_thread_rtz.c'),
            '-o', str(work / 'test_spu_e1540_4be0'),
        ]
        if args.sanitize:
            cmd[1:1] = ['-g', '-fsanitize=address,undefined']
        subprocess.run(cmd, check=True)
        subprocess.run([str(work / 'test_spu_e1540_4be0')], check=True)


if __name__ == '__main__':
    main()
