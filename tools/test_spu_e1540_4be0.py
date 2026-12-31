#!/usr/bin/env python3
"""Compile and run the e1540 0x4CC4/0x4BE0 differential test and microbenchmark."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

import specialize_e1540_4be0 as spec
import specialize_spu_bi as bi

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

    with tempfile.TemporaryDirectory(prefix='motorstorm-e1540-4be0-') as tmp:
        work = Path(tmp)
        registry = src_path.parents[1] / 'jobmods_register.c'
        fused, _ = bi.generate(original, registry.read_text())
        fused_path, composed_path = work / 'fused.c', work / 'composed.c'
        specialize = [
            'python3', str(ROOT / 'tools/specialize_e1540_4be0.py'),
            '--input', str(fused_path), '--output', str(composed_path),
            '--bi-original', str(src_path), '--bi-registry', str(registry),
        ]
        fused_path.write_text(fused)
        subprocess.run(specialize, check=True)
        composed = composed_path.read_text()
        assert 'ms_bi_jobmod_aeb1309d94e0_e1540_' in composed
        fused_path.write_bytes(fused.replace('\n', '\r\n', 1).encode('utf-8'))
        rejected = subprocess.run(specialize, capture_output=True, text=True)
        assert rejected.returncode and 'does not match regenerated source' in rejected.stderr
        assert composed_path.read_text() == composed

        flags = [
            'clang', '-O2', '-mcpu=apple-m1', '-std=gnu17', '-UNDEBUG',
            '-fno-strict-aliasing', '-fwrapv', '-ffp-contract=off',
            '-DSPU_LS_NEON', '-DSPU_LS_DIAGNOSTICS=0',
            '-DMOTORSTORM_SPU_THREAD_RTZ',
            '-include', str(ROOT / 'port/spu_thread_rtz.h'),
            '-include', str(ROOT / 'port/spu_shufb_neon.h'),
            '-I' + str(work),
            '-I' + str(ROOT / 'port'),
            '-I' + str(ROOT / 'vendor/ps3recomp/runtime/spu'),
            '-I' + str(ROOT / 'vendor/ps3recomp/include'),
        ]
        if args.sanitize:
            flags[1:1] = ['-g', '-fsanitize=address,undefined']

        probe = work / 'test_4be0_enabled'
        subprocess.run(
            [*flags, '-x', 'c', '-', '-o', str(probe)],
            input='#include "spu_helpers.h"\n#include "spu_e1540_4be0.h"\n'
                  'int main(int argc, char **argv) {\n'
                  '    return argc != 3 || ms_e1540_4be0_enabled() != atoi(argv[1])\n'
                  '        || ms_e1540_4be0_fz() != atoi(argv[2]);\n'
                  '}\n',
            text=True, check=True,
        )
        toggle, fz = 'MOTORSTORM_SPU_4BE0_NATIVE', 'MOTORSTORM_SPU_4BE0_FZ'
        guards = ('SPU_PCHIST', 'SPU_HOST_DEPTH_MAX')
        env = {key: value for key, value in os.environ.items() if key not in (toggle, fz, *guards)}
        for overrides, *expected in (({}, '1', '1'), ({toggle: '0'}, '0', '1'), ({fz: '0'}, '1', '0'),
                                     ({guards[0]: '1'}, '0', '1'), ({guards[1]: '1'}, '0', '1')):
            subprocess.run([str(probe), *expected], env={**env, **overrides}, check=True)
        print('PASS 5 runtime toggle cases (unset, native 0, FZ 0, PCHIST, host depth)', flush=True)

        subprocess.run([*flags, '-DMOTORSTORM_SPU_CTX_TRAMPOLINE=1',
                        '-I' + str(src_path.parent), '-c', str(composed_path),
                        '-o', str(work / 'composed.o')], check=True)

        for label, before_fns, output in (
            ('native', orig_fns, changed), ('BI + native', spec.functions(fused), composed),
        ):
            new_fns = spec.functions(output)
            # Only 0x4CC4 changes and its original fallback body stays verbatim.
            for pc, before in before_fns.items():
                if pc == spec.ENTRY_PC:
                    assert before[3] in new_fns[pc][3], 'Fallback 0x4CC4 body altered'
                else:
                    assert new_fns[pc][0] == before[0], f'Unexpected change in 0x{pc:X}'

            if label == 'native':
                inc = (
                    f'void {spec.MODULE}_spu_func_00004BE0(spu_context* ctx);\n'
                    f'void {spec.MODULE}_spu_func_00004CC4(spu_context* ctx);\n'
                    + new_fns[0x4BE0][0] + '\n'
                    + new_fns[0x4CC4][0] + '\n'
                )
                (work / 'e1540_4be0.inc').write_text(inc)
                module_flags = []
            else:
                module_flags = ['-DMOTORSTORM_SPU_4BE0_FULL_MODULE', '-DMOTORSTORM_JOB_MERGE_TEST',
                                '-Wl,-dead_strip',
                                '-I' + str(src_path.parent), str(composed_path)]
            program = work / 'test_spu_e1540_4be0'
            print(f'Differential replay: {label}', flush=True)
            subprocess.run([*flags, '-DMOTORSTORM_SPU_4BE0_TEST',
                            str(ROOT / 'port/tests/test_spu_e1540_4be0.c'),
                            str(ROOT / 'port/spu_thread_rtz.c'), *module_flags,
                            '-o', str(program)], check=True)
            subprocess.run([str(program)], check=True)


if __name__ == '__main__':
    main()
