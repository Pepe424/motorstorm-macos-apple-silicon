#!/usr/bin/env python3
"""Compile and run the e1CD90 0x1CA70/0x1D008 differential test and microbenchmark."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

import patch_spu_support
import specialize_e1cd90_neon as spec

ROOT = Path(__file__).resolve().parents[1]
BLOCKS = (0x1CDE8, 0x1CFB0, 0x1D1A8, 0x1D1D8)  # lifted blocks between the two native ones


def find_source(explicit):
    if explicit:
        return explicit  # reading it fails if it is missing; never test another file instead
    for path in (ROOT / 'port/spu' / spec.MODULE / 'spu_recomp.c',
                 ROOT.parent / 'macos/port/spu' / spec.MODULE / 'spu_recomp.c'):
        if path.is_file():
            return path
    raise SystemExit(f'Could not locate {spec.MODULE}/spu_recomp.c; pass --source')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, help='lifted spu_recomp.c, or its patch_spu_support.py output')
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--cases', default='60000')
    args = parser.parse_args()

    source = patch_spu_support.patch(find_source(args.source).read_text())
    changed = spec.generate(source)

    # Only the include, the native functions and the two hooks are added; #358 stays.
    kept = changed
    for pc in spec.FUNCTIONS:
        original, hooked = spec.function(source, pc), spec.function(changed, pc)
        head, rest = original.split('\n', 1)
        assert hooked.startswith(head) and hooked.endswith(rest), f'Fallback 0x{pc:X} body altered'
        start = kept.index('#if !TARGET_OS_IPHONE && defined(__aarch64__)')
        end = kept.index(hooked)
        kept = kept[:start] + original + kept[end + len(hooked):]
        for mutated in (source.replace(original, original.replace('spu_fm(', 'spu_fa(', 1)),
                        source.replace(original, '')):
            try:
                spec.generate(mutated)
            except ValueError:
                pass
            else:
                raise AssertionError(f'Accepted a changed 0x{pc:X}')
    assert kept.replace('#include "spu_e1cd90_neon.h"\n', '') == source, 'Unexpected change outside the hooks'
    assert patch_spu_support.SCALED in changed

    with tempfile.TemporaryDirectory(prefix='motorstorm-e1cd90-neon-') as tmp:
        work = Path(tmp)
        begin = changed.index('#if !TARGET_OS_IPHONE && defined(__aarch64__)')
        last = spec.function(changed, 0x1D008)
        region = changed[begin:changed.index(last)] + last
        (work / 'e1cd90_neon.inc').write_text(
            region + ''.join(spec.function(changed, pc) for pc in BLOCKS if spec.function(changed, pc) not in region))
        flags = ['clang', '-O2', '-mcpu=apple-m1', '-std=gnu17', '-UNDEBUG', '-Wall',
                 '-Wno-unused-but-set-variable', '-Wno-unused-function',
                 '-fno-strict-aliasing', '-fwrapv', '-ffp-contract=off',
                 '-DSPU_LS_NEON', '-DSPU_LS_DIAGNOSTICS=0', '-DMOTORSTORM_SPU_THREAD_RTZ',
                 '-include', str(ROOT / 'port/spu_thread_rtz.h'),
                 '-include', str(ROOT / 'port/spu_shufb_neon.h'),
                 *('-I' + str(path) for path in (work, ROOT / 'port', ROOT / 'vendor/ps3recomp/runtime/spu',
                                                 ROOT / 'vendor/ps3recomp/include'))]
        if args.sanitize:
            flags += ['-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']

        probe = work / 'probe'
        subprocess.run([*flags, '-x', 'c', '-', '-o', str(probe)], text=True, check=True,
                       input='#include "spu_helpers.h"\n#include "spu_e1cd90_neon.h"\n'
                             'int main(int argc, char** argv) {\n'
                             '    return argc != 2 || ms_e1cd90_neon_enabled() != atoi(argv[1]);\n}\n')
        env = {k: v for k, v in os.environ.items() if k != 'MOTORSTORM_SPU_E1CD90_NEON'}
        for expected, extra in (('1', {}), ('0', {'MOTORSTORM_SPU_E1CD90_NEON': '0'}),
                                ('1', {'MOTORSTORM_SPU_E1CD90_NEON': '1'})):
            subprocess.run([str(probe), expected], env={**env, **extra}, check=True)
        print('PASS hash guard, fallback bodies, #358 patch, 3 runtime toggle cases', flush=True)

        program = work / 'test'
        subprocess.run([*flags, '-DMOTORSTORM_SPU_E1CD90_TEST', str(ROOT / 'port/tests/test_spu_e1cd90_neon.c'),
                        str(ROOT / 'port/spu_thread_rtz.c'), '-o', str(program)], check=True)
        for wide in ('1', '0'):
            print(f'MOTORSTORM_SPU_WIDE_RTZ={wide}', flush=True)
            subprocess.run([str(program), args.cases], env={**env, 'MOTORSTORM_SPU_WIDE_RTZ': wide}, check=True)


if __name__ == '__main__':
    main()
