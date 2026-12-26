#!/usr/bin/env python3
"""Compare the fused e1540 job with its unmodified lift, and check that no
other SPU job module changes (#51).

Every lifted block is entered with synthetic registers and local store, and
runs through the real resolver, drain loop and channel code. --bench times the
same two builds; synthetic inputs are not a gameplay benchmark.
"""
import argparse
import collections
import os
from pathlib import Path
import re
import statistics
import subprocess
import tempfile

import specialize_job_merge as merge
import specialize_spu_bi as bi

ROOT = merge.ROOT
SPU = ROOT / 'port/spu'
RUNTIME = ROOT / 'vendor/ps3recomp/runtime/spu'
SITE = re.compile(r'ctx->int_enable = ([01]); ctx->pc = 0x([0-9A-F]+); if \(ms_bi_hop')
FALLBACK_MODES = {4: 'saved interrupt', 5: 'policy mode off', 6: 'no resident overlay',
                  7: 'other module header', 8: 'code span', 9: 'resident task',
                  10: 'job-start trace', 11: 'flow trace', 12: 'slow hooks'}
FLAGS = ['-O2', '-std=gnu17', '-UNDEBUG', '-fno-strict-aliasing', '-fwrapv', '-ffp-contract=off',
         '-DSPU_LS_NEON', '-DMOTORSTORM_SPU_THREAD_RTZ', '-DMOTORSTORM_SPU_CTX_TRAMPOLINE=1',
         '-include', ROOT / 'port/spu_thread_rtz.h', f'-I{ROOT}/port', f'-I{RUNTIME}',
         f'-I{ROOT}/vendor/ps3recomp/include', f'-I{SPU}/{bi.MODULE}']
ENV = dict(os.environ, SPU_FAST_DISPATCH='1', SPU_LEAN_DISPATCH='1')
ENV.setdefault('DEVELOPER_DIR', '/Applications/Xcode.app/Contents/Developer')


def run(*argv, cwd=ROOT, **kw):
    return subprocess.run(list(map(str, argv)), cwd=cwd, check=True, env=ENV, **kw)


def check_other_modules(work, base):
    """Merged modules must match the base tools' output; the rest are untouched lifts."""
    old = work / 'base'
    old.mkdir()
    archive = run('git', 'archive', base, 'tools', 'port', capture_output=True).stdout
    run('tar', '-x', '-C', old, input=archive)
    (old / 'port/spu').symlink_to(SPU)
    (old / 'vendor').symlink_to(ROOT / 'vendor')
    lifts = sorted(SPU.glob('jobmod_*/spu_recomp.c'))
    before = {p: p.read_bytes() for p in lifts}
    run('python3', ROOT / 'tools/specialize_spu_bi.py', '--generate', work / 'e1540.c')
    assert all(p.read_bytes() == data for p, data in before.items())
    for module in merge.HASHES:
        outputs = []
        for name, tree in (('base', old), ('new', ROOT)):
            source = SPU / module / 'spu_recomp.c'
            steps = [('scopes', 'specialize_job_arithmetic.py', []),
                     ('merged', 'specialize_job_merge.py', ['--module', module])]
            if module.endswith('e12230'):
                steps.insert(0, ('cull', 'test_spu_culling_scope.py', []))
            for step, tool, extra in steps:
                output = work / f'{name}_{step}.c'
                given = [] if step == 'cull' else ['--input', source]
                run('python3', tree / 'tools' / tool, *extra, *given, '--generate', output,
                    cwd=tree, stdout=subprocess.DEVNULL)
                source = output
            # An include names the absolute path of its own checkout.
            outputs.append(source.read_bytes().replace(str(tree.resolve()).encode(), b'ROOT'))
        assert outputs[0] == outputs[1], f'{module}: output differs from {base}'
    print(f'Other modules: {len(lifts) - 1} byte-identical to {base} '
          f'({len(merge.HASHES)} generated, {len(lifts) - 1 - len(merge.HASHES)} raw lifts)')


def build(work, name, source, *extra):
    program = work / name
    runtime = [p for p in sorted(RUNTIME.glob('*.c')) if p.name not in ('spu_drain.c', 'spu_interp.c')]
    clock = '-Dclock_gettime=test_clock'
    harness = ROOT / 'port/tests/test_spu_bi.c'
    objects = []
    def compile_one(path, tag, *flags):
        objects.append(work / f'{name}_{tag}.o')
        run('clang', *FLAGS, *extra, *flags, '-w', '-c', path, '-o', objects[-1])
    for path in runtime:
        compile_one(path, path.stem, clock)
    compile_one(harness, 'drain', clock, '-DSPU_BI_WRAP_DRAIN')
    compile_one(harness, 'main', f'-DMODULE_REGISTER={bi.MODULE}_spu_recomp_register')
    # Synthetic counters can make a loop inside a block endless, so bound those.
    text = source.read_text()
    bounded = work / f'{name}_module.c'
    bounded.write_text('#include "spu_context.h"\nvoid test_loop(spu_context*);\n' +
                       re.sub(r'goto (\w*loc_\w+);', r'{ test_loop(ctx); goto \1; }', text))
    compile_one(bounded, 'module', '-Dspu_wrch=test_wrch', '-DMOTORSTORM_JOB_MERGE_TEST')
    compile_one(ROOT / 'port/spu_thread_rtz.c', 'rtz')
    run('clang', '-O2', *extra, *objects, '-o', program)
    return program


def replay(program, *args):
    log = program.with_suffix('.log')
    with open(log, 'w') as errors:
        result = subprocess.run([program, SPU / f'jobmods/{bi.MODULE}.bin', *map(str, args)],
                                stdout=subprocess.PIPE, stderr=errors, text=True, env=ENV)
    if result.returncode:
        raise SystemExit(f'{program.name} exited {result.returncode}: ' + log.read_text()[-400:])
    return result.stdout.splitlines()


def compare(work, original, fused, trials):
    bodies = merge.functions((SPU / bi.MODULE / 'spu_recomp.c').read_text())
    entries = [f'{pc:X}' for pc in bodies]
    rows = [replay(p, trials, 'replay', *entries) for p in (original, fused)]
    assert len(rows[0]) == len(rows[1]) == len(entries) * trials * 14
    hops, taken, commands, resumed = collections.Counter(), set(), 0, 0
    for a, b in zip(*map(lambda r: map(str.split, r), rows)):
        assert a[:-1] == b[:-1], f'state differs:\n{a}\n{b}'
        assert a[-1] == '0'
        mode = int(b[1])
        hops[mode] += int(b[-1])
        commands += int(b[-2])
        resumed += int(b[-5]) > 0
        if mode == 1 and b[-3] == '2':
            taken.add((int(b[0], 16), int(b[-4], 16)))
    # Each fused site that enables interrupts, entered with an event pending.
    report = bi.generate((SPU / bi.MODULE / 'spu_recomp.c').read_text(),
                         (SPU / 'jobmods_register.c').read_text())[0]
    sites, block = [], None
    for line in report.splitlines():
        if label := re.match(r'\s*merged_([0-9A-F]+):', line):
            block = int(label[1], 16)
        if site := SITE.search(line):
            sites.append((block, int(site[2], 16), site[1] == '1'))
    enabling = {(b, t) for b, t, on in sites if on}
    print(f'Replay: {len(rows[0])} trials over {len(entries)} blocks identical (registers, channels, '
          f'256 KiB local store, {commands} DMA commands, memory)')
    print(f'Fused hops: {sum(hops.values())}; trials with an interrupt: {resumed}; '
          f'pending event taken at {len(enabling & taken)}/{len(enabling)} enabling sites '
          f'({len(sites)} fused sites)')
    assert enabling and enabling <= taken, sorted(map(lambda s: tuple(map(hex, s)), enabling - taken))
    assert hops[0] and hops[13]
    print('Fused hops by mode:', dict(sorted(hops.items())))
    # The resolver restores the overlay or saved state itself, after which
    # fusing may resume, so only permanent conditions must stay at zero.
    for mode in (5, 11, 12):
        assert not hops[mode], FALLBACK_MODES[mode]


def bench(work, original, fused, entries):
    samples = {original: [], fused: []}
    for _ in range(10):
        for program in (original, fused):
            samples[program].append([list(map(int, r.split()[1:])) for r in
                                     replay(program, 4000, 'bench', *entries)])
    for i, entry in enumerate(entries):
        a, b = ([s[i][0] / 4000 for s in samples[p]] for p in (original, fused))
        hops = samples[original][0][i][1] / 4000
        assert samples[fused][0][i][1:] == samples[original][0][i][1:]
        x, y = statistics.median(a), statistics.median(b)
        print(f'0x{entry}: {hops:.1f} hops, median {x:.1f} -> {y:.1f} ns per run '
              f'({(x - y) / x * 100:+.1f}% time saved), ranges {min(a):.1f}-{max(a):.1f} / {min(b):.1f}-{max(b):.1f}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', default='main', help='revision the other modules must match')
    parser.add_argument('--trials', type=int, default=40, help='trials per block and mode')
    parser.add_argument('--bench', nargs='*', metavar='ENTRY', help='time these entry PCs instead')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='motorstorm-spu-bi-') as folder:
        work = Path(folder)
        check_other_modules(work, args.base)
        extra = ['-flto=thin'] if args.bench is not None else []
        original = build(work, 'original', SPU / bi.MODULE / 'spu_recomp.c', *extra)
        fused = build(work, 'fused', work / 'e1540.c', *extra)
        if args.bench is None:
            compare(work, original, fused, args.trials)
        else:
            bench(work, original, fused, args.bench or ['5540'])


if __name__ == '__main__':
    main()
