#!/usr/bin/env python3
"""Verify the exact lifted WWS regions and benchmark both runtime toggle arms."""
import argparse
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tempfile

import patch_spu_support
import specialize_e1cd90_neon as e1
import specialize_job_merge as merge
import specialize_native_geometry as geometry
import specialize_spu_neon_leaves as spec
import specialize_spu_pipeline as pipeline
import specialize_wws_chain as wws_chain

ROOT = Path(__file__).resolve().parents[1]


def fixture(spu_dir, work):
    chunks = []
    rejected = 0
    for module, pcs in spec.HASHES.items():
        original = (spu_dir / module / 'spu_recomp.c').read_text()
        if module == spec.E1CD90:
            forms = [e1.generate(patch_spu_support.patch(original))]
        else:
            merged, _ = merge.generate(original, original, module, inline_leaf=True)
            merged, _ = pipeline.generate(merged, 'jobs')
            cull_path = work / f'{module}_cull.c'
            subprocess.run([sys.executable, str(ROOT / 'tools/test_spu_culling_scope.py'),
                            '--generate', str(cull_path)], check=True)
            chained, _ = merge.generate(cull_path.read_text(), original, module, inline_leaf=True)
            chained, _ = pipeline.generate(chained, 'jobs')
            chained = wws_chain.generate(geometry.generate(chained))
            forms = [original, merged, chained]
        for source in forms:
            native = spec.generate(source, module)
            for pc in pcs:
                body = spec.function(source, module, pc)
                for mutated in (source.replace(body, body.replace('        ', '         ', 1)),
                                source.replace(body, '')):
                    try:
                        spec.generate(mutated, module)
                    except ValueError:
                        rejected += 1
                    else:
                        raise AssertionError(f'Accepted changed or absent 0x{pc:X}')
            if source is not forms[-1]:
                continue
            for pc in pcs:
                body = spec.function(source, module, pc)
                symbol = f'{module}_spu_func_{pc:08X}'
                called = set(re.findall(rf'{module}_spu_func_[0-9A-F]{{8}}', body)) - {symbol}
                for name in sorted(called):
                    target = int(name[-8:], 16)
                    chunks.append(f'void {name}(spu_context* ctx) {{ ctx->steps += {target}; }}\n')
                chunks.append(body.replace(symbol, f'lifted_{pc:X}', 1))
                pat = rf'^static __attribute__\(\(noinline\)\) int ms_spu_neon_{pc:08X}_\d+\(.*?^\}}\n'
                chunks.extend(re.findall(pat, native, re.M | re.S))
                hooked = spec.function(native, module, pc).replace(symbol, f'hooked_{pc:X}', 1)
                hooked = re.sub(r'(ms_spu_neon_(?:[0-9A-F]{8}_\d+|fill))\(ctx\)',
                                rf'checked<0x{pc:X}, \1>(ctx)', hooked)
                chunks.append(hooked)
    return ''.join(chunks), rejected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    default = ROOT / 'port/spu'
    if not default.is_dir():
        default = ROOT.parent / 'macos/port/spu'
    parser.add_argument('--spu-dir', type=Path, default=default)
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--bench', action='store_true')
    args = parser.parse_args()
    if args.sanitize and args.bench:
        parser.error('Run timings without sanitizers')
    sdk = ROOT / 'vendor/ps3recomp'
    with tempfile.TemporaryDirectory(prefix='spu-neon-leaves-') as tmp:
        work = Path(tmp)
        text, rejected = fixture(args.spu_dir, work)
        (work / 'leaves.inc').write_text(text)
        print(f'PASS {rejected} rejected hash mutations/deletions; raw, job-merged, and wws-chain lifts accepted', flush=True)
        flags = ['-O3', '-UNDEBUG', '-fwrapv', '-fno-strict-aliasing', '-ffp-contract=off',
                 '-DSPU_LS_NEON', '-DSPU_LS_DIAGNOSTICS=0', '-DMOTORSTORM_SPU_THREAD_RTZ',
                 '-include', str(ROOT / 'port/spu_thread_rtz.h'),
                 *('-I' + str(d) for d in (ROOT / 'port', sdk / 'runtime/spu', sdk / 'include', work))]
        if args.sanitize:
            flags += ['-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
        subprocess.run(['clang', *flags, '-std=gnu17', '-c', str(ROOT / 'port/spu_thread_rtz.c'),
                        '-o', str(work / 'rtz.o')], check=True)
        program = work / 'test'
        subprocess.run(['clang++', *flags, '-std=gnu++23', *(['-DLEAVES_BENCH'] if args.bench else []),
                        str(ROOT / 'port/tests/test_spu_neon_leaves.cpp'), str(work / 'rtz.o'),
                        '-o', str(program)], check=True)
        env = {k: v for k, v in os.environ.items() if k != 'MOTORSTORM_SPU_NEON_LEAVES'}
        if args.bench:
            samples = {}
            for enabled in ('0', '1') * 6:
                output = subprocess.check_output([str(program), enabled], text=True,
                                                 env={**env, 'MOTORSTORM_SPU_NEON_LEAVES': enabled})
                for line in output.splitlines():
                    leaf, ns = line.split()
                    samples.setdefault((leaf, enabled), []).append(float(ns))
            for leaf in ('144E4', '51B8', '16320'):
                off, on = (samples[leaf, arm] for arm in ('0', '1'))
                print(f'{leaf}: {statistics.median(off):.2f} -> {statistics.median(on):.2f} ns/call')
                print(f'  off {off}\n  on  {on}')
        else:
            for toggle in (None, '0', '1'):
                extra = {} if toggle is None else {'MOTORSTORM_SPU_NEON_LEAVES': toggle}
                print(f'Toggle {toggle if toggle is not None else "unset"}', flush=True)
                subprocess.run([str(program), toggle or '1'], env={**env, **extra}, check=True)


if __name__ == '__main__':
    main()
