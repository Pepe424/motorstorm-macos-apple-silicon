#!/usr/bin/env python3
"""Compare the fused e1540, e1CD90 and e12230 jobs with the same build without
bi fusion, and check that no other SPU job module changes (#51).

e1540 is compared with its lift. The other two come from the project's CMake
rules with the shipping options, so the reference has every other pass. Every
lifted block is entered with synthetic registers and local store, and runs
through the real resolver, drain loop and channel code, with the overlay
dispatch table off and on. --bench times the e1540 builds; synthetic inputs are
not a gameplay benchmark.
"""
import argparse
import collections
import json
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
BLOCK = re.compile(r'\s*merged_([0-9A-F]+):|void \w+_spu_func_([0-9A-F]+)\(')
NEVER_FUSED = {5: 'policy mode off', 11: 'flow trace', 12: 'slow hooks'}
# Replay mode -> the other module that owns the target address, by image after the job's own.
CONFLICTS = {6: ('resident overlay', 1), 7: ('module header', 2),
             8: ('code span', 3), 9: ('resident task', 4)}
E1CD90, E12230 = bi.LAST
SHIPPING = [f'-DMOTORSTORM_{name}=ON' for name in (
    'CULL_SCOPE', 'JOB_MERGE', 'MACOS_HOT_THINLTO', 'MACOS_JOB_CALL_MERGE', 'NATIVE_GEOMETRY', 'SPU_THREAD_RTZ')]
FLAGS = ['-O2', '-std=gnu17', '-UNDEBUG', '-fno-strict-aliasing', '-fwrapv', '-ffp-contract=off',
         '-DSPU_LS_NEON', '-DMOTORSTORM_SPU_THREAD_RTZ', '-DMOTORSTORM_SPU_CTX_TRAMPOLINE=1',
         '-include', ROOT / 'port/spu_thread_rtz.h', f'-I{ROOT}/port', f'-I{RUNTIME}',
         f'-I{ROOT}/vendor/ps3recomp/include']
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


def configured_chains(work):
    """Run the project's own SPU pass rules; return {module: (last pass input, fused output)}."""
    text = (ROOT / 'port/CMakeLists.txt').read_text()
    rules = text[text.index('option(PORT_ENABLE_SPU'):text.index('add_library(${PROJECT_NAME} STATIC')]
    properties = text[text.index('if(SPU_SOURCES)\n    set_source_files_properties('):
                      text.index('option(MOTORSTORM_APPROX_HOT_SPU')]
    thinlto = re.search(r'^    foreach\(hot_src .*?^    endforeach\(\)$', text, re.M | re.S)[0]
    port = work / 'chain/port'
    port.mkdir(parents=True)
    (port.parent / 'tools').symlink_to(ROOT / 'tools')
    for path in (ROOT / 'port').iterdir():
        if path.name != 'CMakeLists.txt':
            (port / path.name).symlink_to(path)
    (port / 'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.20)\nproject(bi_chain C)\n' + rules +
        'file(WRITE "${CMAKE_BINARY_DIR}/sources" "${SPU_SOURCES}")\n'
        'set(CMAKE_EXPORT_COMPILE_COMMANDS ON)\nset(CMAKE_C_STANDARD 17)\nif(BI_LAST_OUTPUTS)\n'
        'add_library(fuse OBJECT ${BI_LAST_OUTPUTS})\nelse()\nadd_custom_target(fuse)\nendif()\n' + properties +
        f'\nif(MOTORSTORM_MACOS_HOT_THINLTO)\n{thinlto}\nendif()\nif(BI_LAST_OUTPUTS)\n'
        'target_include_directories(fuse PRIVATE "${PS3RECOMP_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}")\n'
        'target_compile_definitions(fuse PRIVATE MOTORSTORM_SPU_THREAD_RTZ SPU_LS_NEON SPU_LS_DIAGNOSTICS=0)\n'
        'target_compile_options(fuse PRIVATE -w -include "${CMAKE_CURRENT_SOURCE_DIR}/spu_thread_rtz.h")\nendif()\n')

    def build(name, *options):
        out = work / 'chain' / name
        for argv in (['cmake', '-G', 'Ninja', '-S', port, '-B', out, f'-DSPU_DIR={SPU}',
                      f'-DPS3RECOMP_DIR={ROOT}/vendor/ps3recomp', *options],
                     ['cmake', '--build', out, '--target', 'fuse']):
            result = subprocess.run(list(map(str, argv)), env=ENV, capture_output=True, text=True)
            assert result.returncode == 0, (result.stdout + result.stderr)[-1500:]
        return out

    fusion = '-DMOTORSTORM_SPU_BI_FUSION=ON'
    registry = (SPU / 'jobmods_register.c').read_text()
    # e12230's last pass differs per configuration; the fusion must follow each of them.
    merged = f'{E12230}_merged.c'
    leaves = tuple(f'{module}_neon_leaves.c' for module in bi.LAST)
    for name, last, options in (
            ('raw', leaves, ()),
            ('cull', leaves, SHIPPING[:1] + SHIPPING[-1:]),
            ('merge', (leaves[0], merged), SHIPPING[:2] + SHIPPING[-1:] + ['-DMOTORSTORM_JOB_ARITHMETIC=ON']),
            ('noleaf', ('spu_e1cd90_neon.c', f'wws_chain/{E12230}.c'), SHIPPING + ['-DMOTORSTORM_SPU_NEON_LEAVES=OFF']),
            ('ship', leaves, SHIPPING)):
        out = build(name, fusion, *options)
        sources = (out / 'sources').read_text().split(';')
        chains = {}
        for module, before in zip(bi.LAST, last):
            before, after = out / before, out / f'{module}_bi.c'
            flags = next(entry['command'] for entry in json.loads((out / 'compile_commands.json').read_text())
                         if entry['file'] == str(after))
            assert ('-flto=thin' in flags) == ('-DMOTORSTORM_MACOS_HOT_THINLTO=ON' in options), flags
            assert str(after) in sources and str(before) not in sources, f'{name}: {module} is not fused last'
            text, fused = before.read_text(), after.read_text()
            lift = (SPU / module / 'spu_recomp.c').read_text()
            expected, report = bi.generate_last(text, registry, module, lift)
            assert fused == expected and report['bi_fused'] == len(bi.LAST[module][1].split())
            # Putting the source blocks back must give the earlier pass output exactly.
            undone = fused.replace(bi.identity_prefix(registry, module), '', 1)
            was, now = bi.definitions(text), bi.definitions(fused)
            for edge in report['edges']:
                pc = int(edge.split('>')[0], 16)
                undone = undone.replace(now[pc][0], was[pc][0], 1)
            assert undone == text, f'{name}: {module} changed outside its fused blocks'
            chains[module] = before, after
    off = build('off', *SHIPPING)
    sources = (off / 'sources').read_text().split(';')
    assert not any(path.endswith('_bi.c') for path in sources)
    assert all(str(off / path) in sources for path in leaves)
    # The native bodies of the earlier passes survive.
    text = chains[E1CD90][1].read_text()
    for name in ('ms_e1cd90_native_0001CA70(ctx)) return;', 'ms_e1cd90_native_0001D008(ctx)) return;',
                 'ms_spu_neon_000144E4_0(ctx)'):
        assert name in text
    text = chains[E12230][1].read_text()
    for name in ('ms_wws_chain_try(ctx)', 'ms_spu_neon_000051B8_0(ctx)', 'ms_spu_neon_fill(ctx)'):
        assert name in text

    # Anything an earlier pass does to a fused block, or a changed lift, stops the build.
    for module, (before, _) in chains.items():
        text, lift = before.read_text(), (SPU / module / 'spu_recomp.c').read_text()
        pc, target = (int(v, 16) for v in bi.LAST[module][1].split()[0].split('>'))
        source, goal = (bi.definitions(text)[v][0] for v in (pc, target))
        call = '{\n        spu_drain_call(ctx, 0x4000);\n'
        for bad_text, bad_lift, message in (
                (text.replace(source, source.replace('{\n', '{\n        ;\n', 1)), lift, 'an earlier pass changed'),
                (text.replace(goal, goal.replace('{\n', call, 1)), lift, 'an earlier pass changed'),
                (text, lift + '/* altered */\n', 'source changed'),
                (text, lift.replace('spu_ila(0x' + f'{target:X}', 'spu_ila(0x0'), 'source changed')):
            try:
                bi.generate_last(bad_text, registry, module, bad_lift)
            except ValueError as error:
                assert message in str(error), error
            else:
                raise AssertionError(f'{module}: altered input accepted')
    counts = ', '.join(f"{m.split('_')[-1]} {len(bi.LAST[m][1].split())}/"
                       f"{len(bi.BI.findall((SPU / m / 'spu_recomp.c').read_text()))}" for m in bi.LAST)
    print(f'CMake pass order: fusion is last and compiles in 5 option sets, off by default; only bi statements change; fused {counts}')
    return chains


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
    run('python3', old / 'tools/specialize_spu_bi.py', '--input', SPU / bi.MODULE / 'spu_recomp.c',
        '--registry', SPU / 'jobmods_register.c', '--generate', work / 'base_e1540.c', stdout=subprocess.DEVNULL)
    assert (work / 'e1540.c').read_bytes() == (work / 'base_e1540.c').read_bytes(), f'e1540 differs from {base}'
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
    print(f'Fused e1540: byte-identical to {base}')
    print(f'Before the last pass: {len(lifts) - 1} other modules byte-identical to {base} '
          f'({len(merge.HASHES)} generated, {len(lifts) - 1 - len(merge.HASHES)} raw lifts)')


def build(work, name, source, module, *extra):
    program = work / name
    runtime = [p for p in sorted(RUNTIME.glob('*.c')) if p.name not in ('spu_drain.c', 'spu_interp.c')]
    clock = '-Dclock_gettime=test_clock'
    image, _ = bi.overlay_identity((SPU / 'jobmods_register.c').read_text(), module)
    harness = ROOT / 'port/tests/test_spu_bi.c'
    objects = []
    def compile_one(path, tag, *flags):
        objects.append(work / f'{name}_{tag}.o')
        run('clang', *FLAGS, f'-I{SPU}/{module}', *extra, *flags, '-w', '-c', path, '-o', objects[-1])
    for path in runtime:
        compile_one(path, path.stem, clock)
    compile_one(harness, 'drain', clock, '-DSPU_BI_WRAP_DRAIN')
    compile_one(harness, 'main', f'-DMODULE_REGISTER={module}_spu_recomp_register',
                f'-DMODULE_IMAGE={image}')
    # Synthetic counters can make a loop inside a block endless, so bound those.
    text = source.read_text()
    bounded = work / f'{name}_module.c'
    bounded.write_text('#include "spu_context.h"\nvoid test_loop(spu_context*);\n' +
                       re.sub(r'goto (\w*loc_\w+);', r'{ test_loop(ctx); goto \1; }', text))
    compile_one(bounded, 'module', '-DSPU_LS_DIAGNOSTICS=0', '-Dspu_wrch=test_wrch',
                '-Dspu_rdch=test_rdch', '-DMOTORSTORM_JOB_MERGE_TEST')
    compile_one(ROOT / 'port/spu_thread_rtz.c', 'rtz')
    if module == E12230:
        compile_one(ROOT / 'port/wws_native_chain.c', 'chain', '-DSPU_LS_DIAGNOSTICS=0')
    run('clang', '-O2', *extra, *objects, '-o', program)
    return program


def replay(program, *args, module=bi.MODULE, cache='1'):
    log = program.with_suffix('.log')
    with open(log, 'w') as errors:
        result = subprocess.run([program, SPU / f'jobmods/{module}.bin', *map(str, args)],
                                stdout=subprocess.PIPE, stderr=errors, text=True,
                                env=dict(ENV, PS3_SPU_OVERLAY_CACHE=cache))
    if result.returncode:
        raise SystemExit(f'{program.name} exited {result.returncode}: ' + log.read_text()[-400:])
    return result.stdout.splitlines()


def compare(module, original, fused, text, trials):
    bodies = merge.functions((SPU / module / 'spu_recomp.c').read_text())
    image, _ = bi.overlay_identity((SPU / 'jobmods_register.c').read_text(), module)
    if module == bi.MODULE:
        edges, runs = bi.AUDITED_EDGES, [(trials, bodies)]
    else:
        # Every block briefly, and the fused blocks with their targets in full.
        edges = {tuple(int(pc, 16) for pc in edge.split('>')) for edge in bi.LAST[module][1].split()}
        runs = [(max(1, trials // 10), bodies), (trials, sorted({pc for edge in edges for pc in edge}))]
    sites, block = [], None
    for line in text.splitlines():
        if label := BLOCK.match(line):
            block = int(label[1] or label[2], 16)
        if site := SITE.search(line):
            sites.append((block, int(site[2], 16), site[1] == '1'))
    assert {(b, t) for b, t, _ in sites} == edges and len(sites) == len(edges)
    # Each fused site that enables interrupts, entered with an event pending.
    enabling = {(b, t) for b, t, on in sites if on}

    hops, taken, commands, resumed, count = collections.Counter(), set(), 0, 0, 0
    diverted = collections.defaultdict(set)
    while runs:
        amount, blocks = runs.pop(0)
        entries = [f'{pc:X}' for pc in blocks]
        reference, *others = (replay(program, amount, 'replay', *entries, module=module, cache=cache)
                              for program, cache in ((original, '0'), (original, '1'), (fused, '0'), (fused, '1')))
        assert len(reference) == len(entries) * amount * 14
        assert others[0] == reference, 'the dispatch table changed the unfused job'
        assert others[1] == others[2], 'the dispatch table changed the fused job'
        count += len(reference)
        for a, b in zip(map(str.split, reference), map(str.split, others[2])):
            assert a[:-1] == b[:-1], f'state differs:\n{a}\n{b}'
            fused_hops = int(b[-1]) - int(a[-1])   # job merge hops are the same in both
            assert fused_hops >= 0 and (module == E12230 or a[-1] == '0')
            mode = int(b[1])
            hops[mode] += fused_hops
            commands += int(b[-2])
            resumed += int(b[-5]) > 0
            if mode == 1 and b[-3] == '2':
                taken.add((int(b[0], 16), int(b[-4], 16)))
            if owner := int(b[-6]):
                assert owner == image + CONFLICTS[mode][1], f'{CONFLICTS[mode][0]}: wrong owner {owner}'
                if b[-3] == '2' and not fused_hops:  # the first bi went through the resolver
                    diverted[mode].add((int(b[0], 16), int(b[-4], 16)))
        rare = {edge for mode in CONFLICTS for edge in edges - diverted[mode]} | enabling - taken
        if not runs and rare and amount == trials:   # a block can leave early on most random operands
            runs = [(trials * 20, sorted({pc for edge in rare for pc in edge}))]
    print(f"{module.split('_')[-1]}: {len(sites)} fused sites")
    for mode, (guard, _) in CONFLICTS.items():
        missing = edges - diverted[mode]
        assert not missing, f'{guard}: no resolver fallback at {sorted((hex(b), hex(t)) for b, t in missing)}'
    print('  Conflicting owner reached through the resolver at every fused site: '
          + ', '.join(guard for guard, _ in CONFLICTS.values()))
    print(f'  Replay: {count} trials over {len(bodies)} blocks identical, dispatch table off and on (registers, '
          f'channels, 256 KiB local store, {commands} DMA commands, memory)')
    print(f'  Fused hops: {sum(hops.values())}; trials with an interrupt: {resumed}; '
          f'pending event taken at {len(enabling & taken)}/{len(enabling)} enabling sites')
    assert enabling <= taken, sorted(map(lambda s: tuple(map(hex, s)), enabling - taken))
    assert hops[0] and hops[13]
    print('  Fused hops by mode:', dict(sorted(hops.items())))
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
        chains = configured_chains(work)
        chains[bi.MODULE] = SPU / bi.MODULE / 'spu_recomp.c', work / 'e1540.c'
        for module in (bi.MODULE, *(() if args.bench is not None else bi.LAST)):
            short = module.split('_')[-1]
            original, fused = (build(work, f'{short}_{name}', source, module, *extra)
                               for name, source in zip(('original', 'fused'), chains[module]))
            if args.bench is None:
                compare(module, original, fused, chains[module][1].read_text(), args.trials)
            else:
                bench(work, original, fused, args.bench or ['5540'])


if __name__ == '__main__':
    main()
