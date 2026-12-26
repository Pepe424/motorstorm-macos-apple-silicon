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
NEVER_FUSED = {5: 'policy mode off', 11: 'flow trace', 12: 'slow hooks'}
# Replay mode -> image of the other module that owns the target address.
CONFLICTS = {6: ('resident overlay', 204), 7: ('module header', 205),
             8: ('code span', 206), 9: ('resident task', 207)}
FLAGS = ['-O2', '-std=gnu17', '-UNDEBUG', '-fno-strict-aliasing', '-fwrapv', '-ffp-contract=off',
         '-DSPU_LS_NEON', '-DMOTORSTORM_SPU_THREAD_RTZ', '-DMOTORSTORM_SPU_CTX_TRAMPOLINE=1',
         '-include', ROOT / 'port/spu_thread_rtz.h', f'-I{ROOT}/port', f'-I{RUNTIME}',
         f'-I{ROOT}/vendor/ps3recomp/include', f'-I{SPU}/{bi.MODULE}']
ENV = dict(os.environ, SPU_FAST_DISPATCH='1', SPU_LEAN_DISPATCH='1')
ENV.setdefault('DEVELOPER_DIR', '/Applications/Xcode.app/Contents/Developer')


def run(*argv, cwd=ROOT, **kw):
    return subprocess.run(list(map(str, argv)), cwd=cwd, check=True, env=ENV, **kw)


def check_configured_input(work):
    """Run the real CMake rule on a configured SPU_DIR that differs from port/spu."""
    text = (ROOT / 'port/CMakeLists.txt').read_text()
    sources, rule = (re.search(rf'^option\({name}.*?^endif\(\)$', text, re.M | re.S)[0]
                     for name in ('PORT_ENABLE_SPU', 'MOTORSTORM_SPU_BI_FUSION'))
    port, lifts, out = work / 'cmake/port', work / 'lifts', work / 'cmake/build'
    port.mkdir(parents=True)
    (port.parent / 'tools').symlink_to(ROOT / 'tools')
    for header in ('spu_bi_fusion.h', 'spu_job_merge.h'):
        (port / header).symlink_to(ROOT / 'port' / header)
    module = lifts / bi.MODULE / 'spu_recomp.c'
    module.parent.mkdir(parents=True)
    registry = lifts / 'jobmods_register.c'
    (port / 'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.20)\nproject(bi_rule NONE)\n'
        f'{sources}\n{rule}\n'
        'add_custom_target(fuse DEPENDS ${SPU_SOURCES})\n')
    source = (SPU / bi.MODULE / 'spu_recomp.c').read_text()
    registration = (SPU / 'jobmods_register.c').read_text()
    module.write_text(source)
    registry.write_text(registration)

    def configure(build, *options):
        return subprocess.run(
            ['cmake', '-G', 'Ninja', '-S', port, '-B', build, f'-DSPU_DIR={lifts}',
             f'-DPS3RECOMP_DIR={ROOT}/vendor/ps3recomp', '-DMOTORSTORM_SPU_BI_FUSION=ON', *options],
            env=ENV, capture_output=True, text=True)

    def rejected(name, *options):
        result = configure(work / 'cmake' / name, *options)
        assert result.returncode and 'requires PORT_ENABLE_SPU=ON' in result.stderr, (
            f'{name}: configure was not rejected\n{result.stderr[-800:]}')

    rejected('spu-off', '-DPORT_ENABLE_SPU=OFF')
    for path in (module, registry):
        hidden = path.rename(path.with_suffix('.hidden'))
        rejected(f'no-{path.stem}')
        hidden.rename(path)
    result = configure(out)
    assert result.returncode == 0, result.stderr[-800:]

    def fuse():
        result = subprocess.run(['cmake', '--build', out, '--target', 'fuse'],
                                env=ENV, capture_output=True, text=True)
        return result.returncode, result.stdout + result.stderr

    code, log = fuse()
    assert code == 0 and '49/64 bi' in log, log[-800:]
    assert 'tools/spu_lift_compat.py' in (out / 'build.ninja').read_text()
    # An interrupt poll is a mechanical lifter change that the source hash ignores.
    poll = ('        if (ctx->int_enable && (ctx->event_status & ctx->event_mask)) '
            '{{ ctx->pc = 0x{0:X}; g_spu_trampoline_fn = {1}; return; }}\n')
    fused = {pc for pc, _ in bi.AUDITED_EDGES}
    plain = next(pc for region in bi.AUDITED_REGIONS for pc in region if pc not in fused)
    drifted = []
    for pc in (min(fused), plain):
        m = merge.functions(source)[pc]
        drifted.append(source[:m.start(3)] + poll.format(pc, m[1]) + source[m.start(3):])
        assert bi.old_form(drifted[-1]) == bi.old_form(source)
    cases = [(module, source, source + '/* altered */\n', 'e1540 source changed'),
             (module, source, drifted[0], 'fused coverage changed'),
             (module, source, drifted[1], 'fused coverage changed'),
             (registry, registration, '', 'expected one overlay registration')]
    for path, good, bad, message in cases:
        path.write_text(bad)
        code, log = fuse()
        assert code and message in log, f'{path.name}: build did not stop with "{message}"\n{log[-800:]}'
        path.write_text(good)
    assert fuse()[0] == 0
    print(f'Configured SPU_DIR: used by the CMake rule; {len(cases)} altered inputs rejected; '
          'SPU off, missing e1540 and missing registry rejected')


def check_ios_guard():
    """The header must refuse an iOS target even when CMake is bypassed."""
    result = subprocess.run(
        ['xcrun', '--sdk', 'iphoneos', 'clang', '-target', 'arm64-apple-ios17.0', '-fsyntax-only',
         f'-I{ROOT}/port', f'-I{RUNTIME}', f'-I{ROOT}/vendor/ps3recomp/include',
         '-x', 'c', ROOT / 'port/spu_bi_fusion.h'], env=ENV, capture_output=True, text=True)
    errors = [line for line in result.stderr.splitlines() if 'error:' in line]
    assert len(errors) == 1 and 'SPU bi fusion is macOS-only' in errors[0], result.stderr[-800:]
    print('iOS target: rejected by spu_bi_fusion.h')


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
    run('python3', ROOT / 'tools/specialize_spu_bi.py', '--input', SPU / bi.MODULE / 'spu_recomp.c',
        '--registry', SPU / 'jobmods_register.c', '--generate', work / 'e1540.c')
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
    diverted = collections.defaultdict(set)
    for a, b in zip(*map(lambda r: map(str.split, r), rows)):
        assert a[:-1] == b[:-1], f'state differs:\n{a}\n{b}'
        assert a[-1] == '0'
        mode = int(b[1])
        hops[mode] += int(b[-1])
        commands += int(b[-2])
        resumed += int(b[-5]) > 0
        if mode == 1 and b[-3] == '2':
            taken.add((int(b[0], 16), int(b[-4], 16)))
        if owner := int(b[-6]):
            assert owner == CONFLICTS[mode][1], f'{CONFLICTS[mode][0]}: wrong owner {owner}'
            if b[-3] == '2' and b[-1] == '0':  # the first bi went through the resolver
                diverted[mode].add((int(b[0], 16), int(b[-4], 16)))
    report = bi.generate((SPU / bi.MODULE / 'spu_recomp.c').read_text(),
                         (SPU / 'jobmods_register.c').read_text())[0]
    sites, block = [], None
    for line in report.splitlines():
        if label := re.match(r'\s*merged_([0-9A-F]+):', line):
            block = int(label[1], 16)
        if site := SITE.search(line):
            sites.append((block, int(site[2], 16), site[1] == '1'))
    # Each fused site that enables interrupts, entered with an event pending.
    enabling = {(b, t) for b, t, on in sites if on}
    for mode, (guard, _) in CONFLICTS.items():
        missing = bi.AUDITED_EDGES - diverted[mode]
        assert not missing, f'{guard}: no resolver fallback at {sorted((hex(b), hex(t)) for b, t in missing)}'
    print(f'Conflicting owner reached through the resolver at all {len(bi.AUDITED_EDGES)} fused sites: '
          + ', '.join(guard for guard, _ in CONFLICTS.values()))
    print(f'Replay: {len(rows[0])} trials over {len(entries)} blocks identical (registers, channels, '
          f'256 KiB local store, {commands} DMA commands, memory)')
    print(f'Fused hops: {sum(hops.values())}; trials with an interrupt: {resumed}; '
          f'pending event taken at {len(enabling & taken)}/{len(enabling)} enabling sites '
          f'({len(sites)} fused sites)')
    assert enabling and enabling <= taken, sorted(map(lambda s: tuple(map(hex, s)), enabling - taken))
    assert hops[0] and hops[13]
    print('Fused hops by mode:', dict(sorted(hops.items())))
    # The resolver restores saved state itself, after which fusing may resume,
    # so only permanent conditions must stay at zero.
    for mode, condition in NEVER_FUSED.items():
        assert not hops[mode], condition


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
        check_configured_input(work)
        check_ios_guard()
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
