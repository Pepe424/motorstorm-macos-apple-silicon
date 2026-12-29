#!/usr/bin/env python3
"""Exercise tooling without a game binary or retail lift."""
import contextlib
import hashlib
import io
import os
import select
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from unittest.mock import patch

import lift_motorstorm_jobs
import patch_frame_step_scale
import patch_grid_hold
import patch_menu_probe
import patch_spu_support
import specialize_ppu_locals

ROOT = Path(__file__).resolve().parents[1]


def test_lift_ignore():
    paths = ['port/spu/file', 'port/spu.previous/file', 'port/spu.stage-test/file',
             'port/spu.old/file', 'port/spu-backup/file']
    ignored = subprocess.check_output(
        ['git', 'check-ignore', '--no-index', '--', *paths], cwd=ROOT, text=True)
    assert ignored.splitlines() == paths, ignored
    tracked = subprocess.check_output(
        ['git', 'ls-files', '-z', '--', 'port/spu*'], cwd=ROOT, text=True).split('\0')
    tracked = [path for path in tracked if path]
    result = subprocess.run(['git', 'check-ignore', '--no-index', '--', *tracked],
                            cwd=ROOT, capture_output=True, text=True)
    assert result.returncode == 1 and not result.stdout, result
    print('PASS #282 ignores 5 lift layouts and no tracked SPU paths')


def test_export_cli():
    with tempfile.TemporaryDirectory(prefix='export-cli-', dir=ROOT) as folder:
        root = Path(folder)
        for directory in ('tools', 'patches', 'research', 'vendor/ps3recomp'):
            (root / directory).mkdir(parents=True)
        script = root / 'tools/export_runtime_patch.py'
        shutil.copyfile(ROOT / 'tools' / script.name, script)
        (root / 'research/ps3recomp-commit.txt').write_text('test base')
        git_stub = root / 'git'
        git_stub.write_text('#!/bin/sh\nif [ "$1" = diff ]; then echo test-patch; fi\n')
        git_stub.chmod(0o755)
        env = dict(os.environ, PATH=f'{root}:{os.environ["PATH"]}')
        target = root / 'patches/ps3recomp-local.patch'
        for argument, status in (('--help', 0), ('--unknown', 2)):
            target.write_bytes(b'original')
            original = target.stat()
            result = subprocess.run([sys.executable, str(script), argument], env=env,
                                    capture_output=True, text=True, timeout=5)
            assert target.read_bytes() == b'original', result
            assert target.stat().st_ino == original.st_ino, result
            assert not target.with_suffix('.patch.tmp').exists()
            assert result.returncode == status, result
            output = result.stdout if status == 0 else result.stderr
            assert 'usage:' in output, result
    print('PASS #290 help and unknown arguments leave the patch untouched')


def test_lift_lock():
    with tempfile.TemporaryDirectory(prefix='lift-lock-', dir=ROOT) as folder:
        root = Path(folder)
        (root / 'port/spu').mkdir(parents=True)
        script = """
import sys
import time
from pathlib import Path
import lift_motorstorm_jobs as lift

lift.ROOT = Path(sys.argv.pop(1))
lift.read_game = lambda: b'test'
lift.source_fingerprint = lambda sdk: b'test fingerprint'

def generate(*args):
    print('generating', flush=True)
    time.sleep(60)

if sys.argv.pop(1) == 'hold':
    lift.lift_spu = generate
else:
    lift.lift_jobs = lift.lift_spu = lambda *args: None

lift.main()
"""
        command = [sys.executable, '-c', script, folder]
        with subprocess.Popen([*command, 'hold'], cwd=ROOT / 'tools',
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as holder:
            try:
                ready, _, _ = select.select([holder.stdout], [], [], 5)
                assert ready and holder.stdout.readline() == 'generating\n'
                for mode in ((), ('--jobs-only',)):
                    result = subprocess.run([*command, 'try', *mode], cwd=ROOT / 'tools',
                                            capture_output=True, text=True, timeout=5)
                    assert result.returncode == 1 and 'SPU lift already running' in result.stderr, result
            finally:
                holder.kill()
                holder.wait(timeout=5)
        result = subprocess.run([*command, 'try', '--jobs-only'], cwd=ROOT / 'tools',
                                capture_output=True, text=True, timeout=5)
        assert result.returncode == 0, result
    print('PASS #277 concurrent lifts fail promptly and SIGKILL releases the lock')


def check_physics_patcher(module, source, functions):
    """The patch applies, runs again cleanly, and refuses a changed function without output."""
    patched = module.patch(source)
    assert patched != source and patched.count(module.INCLUDE) == 1
    assert module.patch(patched) == patched
    for function in functions:
        entry = source.index(f'void {function}(')
        end = source.index('\n', entry) + 1
        changed = source[:end] + '        changed();\n' + source[end:]
        try:
            module.patch(changed)
        except ValueError as error:
            assert f'{function} changed' in str(error), error
        else:
            raise AssertionError(f'{function} hash mismatch accepted')
    return patched


def check_grid_hold(source, spell):
    patched = check_physics_patcher(patch_grid_hold, source, ('func_0007F734', 'func_0008BBF8'))
    grid = patch_grid_hold
    assert grid.restore(patched) == source
    setter = grid.find_function(source, "0007F734")[0]
    hold = grid.find_function(source, "0008BBF8")[0]
    legacy = source.replace(setter, grid.LEGACY_INCLUDE + grid.patch_setter(setter))
    legacy = legacy.replace(hold, grid.patch_hold(hold))
    assert grid.restore(legacy) == source
    assert grid.patch(legacy) == patched
    assert f"#else\n{setter}#endif\n" in patched
    retail_call = next(line for line in hold.splitlines(True) if grid.CALL in line)
    assert f"#else\n{retail_call}#endif\n" in patched
    for text in (grid.KEEP_SETTER, grid.WRAPPER, grid.KEEP_SKIP, grid.STEP,
                 spell(grid.KEEP_Y), grid.macos_only(spell(grid.SAVE)) + spell(grid.ADD), spell(grid.KEEP_CALL)):
        assert patched.count(text) == 1, text


def test_physics_patchers():
    def private(text):
        return re.sub(r'ctx->([gf])pr\[(\d+)\]', lambda m: ('r' if m[1] == 'g' else 'f') + m[2], text)

    grid = patch_grid_hold
    setter = (grid.SETTER + '        if (((ctx->' + grid.SKIP
              + '        ctx->lr = 0x0007F884; getter(ctx);\n        loc_0007F98C:;\n}\n')
    hold = grid.HOLD + grid.ADD + '        ctx->lr = 0x0008C85C;' + grid.CALL + '\n}\n'
    setter_locals = setter.replace('ctx->cr', 'cr').replace(
        grid.SETTER, grid.SETTER + ''.join(f'        uint64_t r{n} = ctx->gpr[{n}];\n' for n in (29, 31)))
    hold_locals = grid.HOLD + ''.join(
        f'        double f{n} = ctx->fpr[{n}];\n' for n in (1, 13, 31)) + private(hold[len(grid.HOLD):])
    digest = lambda text: hashlib.sha256(text.encode()).hexdigest()
    digests = {'0007F734': (digest(setter), digest(setter_locals)),
               '0008BBF8': (digest(hold), digest(hold_locals))}
    with patch.object(grid, 'DIGESTS', digests):
        check_grid_hold('// lift\n' + setter + hold, str)
        check_grid_hold('// lift\n' + setter_locals + hold_locals, private)
    support = patch_spu_support
    job = f'void {support.FUNCTION}(spu_context* ctx) {{\n{support.SPLAT}}}\n'
    with patch.object(support, 'DIGEST', digest(job)):
        assert support.SCALED in check_physics_patcher(support, '// lift\n' + job, (support.FUNCTION,))
    print('PASS #358 physics patchers: raw and locals forms, rerun, hash mismatch')

    unit = ROOT / 'port/recompiled/ppu_recomp_002.cpp'
    job = ROOT / 'port/spu/jobmod_cf284ea1fded_e1CD90/spu_recomp.c'
    if not (unit.exists() and job.exists()):
        print('SKIP: #358 physics patchers on the real lift (no local lift)')
        return
    lifted = unit.read_text()
    check_grid_hold(lifted, str)
    check_grid_hold(specialize_ppu_locals.generate_all(lifted)[0], private)
    assert support.SCALED in check_physics_patcher(support, job.read_text(), (support.FUNCTION,))
    print('PASS #358 physics patchers on the real lift')


def find_ios_sdk():
    try:
        sdk = subprocess.check_output(
            ['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'],
            stderr=subprocess.DEVNULL, text=True, timeout=10,
        ).strip()
    except (OSError, subprocess.CalledProcessError):
        return None
    return sdk or None


def test_menu_probe_guards():
    ios_sdk = find_ios_sdk()
    stub_header = (
        '#include <cstdint>\n'
        'struct ppu_context { uint64_t gpr[32]; double fpr[32]; uint64_t lr; };\n'
        'double ppu_fadd(double a, double b);\n'
        'double ppu_fp_single(double a);\n'
        'uint8_t vm_read8(uint64_t addr);\n'
        'uint64_t vm_read64(uint64_t addr);\n'
        'void target_fn(ppu_context* ctx);\n'
        '#define PPU_MM_SNAP\n'
    )

    def sanitize_includes(source):
        return (
            source.replace('#include "ppu_recomp.h"', '// include ppu_recomp.h')
            .replace('#include "ppu_locals.h"', '// include ppu_locals.h')
            .replace('#include "ppu_vmx.h"', '// include ppu_vmx.h')
        )

    def preprocess_ios(source):
        result = subprocess.run(
            ['clang', '-E', '-P', '-x', 'c++', '-target', 'arm64-apple-ios17.0', '-isysroot', ios_sdk, '-'],
            input=sanitize_includes(source), capture_output=True, text=True, timeout=30,
        )
        assert result.returncode == 0, result.stderr
        return [line for line in result.stdout.splitlines() if line.strip()]

    def check_macos_syntax(source):
        result = subprocess.run(
            ['clang', '-fsyntax-only', '-x', 'c++', '-'],
            input=stub_header + sanitize_includes(source), capture_output=True, text=True, timeout=30,
        )
        assert result.returncode == 0, result.stderr

    def private(text):
        return re.sub(r'ctx->([gf])pr\[(\d+)\]', lambda m: ('r' if m[1] == 'g' else 'f') + m[2], text)

    def locals_prologue(body):
        gprs = sorted({int(m) for m in re.findall(r'ctx->gpr\[(\d+)\]', body)})
        fprs = sorted({int(m) for m in re.findall(r'ctx->fpr\[(\d+)\]', body)})
        decls = ''.join(f'    uint64_t r{n} = ctx->gpr[{n}];\n' for n in gprs)
        decls += ''.join(f'    double f{n} = ctx->fpr[{n}];\n' for n in fprs)
        head, rest = body.split('\n', 1)
        if rest.startswith('    PPU_MM_SNAP\n'):
            return head + '\n    PPU_MM_SNAP\n' + decls + private(rest[len('    PPU_MM_SNAP\n'):])
        return head + '\n' + decls + private(rest)

    digest = lambda text: hashlib.sha256(text.encode()).hexdigest()
    frame_step = patch_frame_step_scale
    menu_probe = patch_menu_probe
    guarded_decls = menu_probe.INCLUDE + menu_probe.macos_only(menu_probe.DECLARATIONS)

    step_fixtures = {}
    step_sites = {}
    for unit, sites in frame_step.SITES.items():
        raw_funcs, loc_funcs = [], []
        unit_sites = {}
        for address, (registers, _, *label) in sites.items():
            original, _ = frame_step.step_lines(registers, address=address)
            if label:
                raw = (f'void func_{address}(ppu_context* ctx) {{\n'
                       f'{label[0]}:\n{original}'
                       f'loc_00223A00:\n{original}'
                       '}\n')
            else:
                raw = f'void func_{address}(ppu_context* ctx) {{\n{original}}}\n'
            loc = locals_prologue(raw)
            raw_funcs.append(raw)
            loc_funcs.append(loc)
            unit_sites[address] = (registers, (digest(raw), digest(loc)), *label)
        step_fixtures[unit] = (''.join(raw_funcs), ''.join(loc_funcs))
        step_sites[unit] = unit_sites

    fn_051 = (
        'void func_0056C0B0(ppu_context* ctx) {\n'
        '        ctx->gpr[0] = vm_read8(ctx->gpr[9] + 0xCC);\n'
        '        ctx->lr = 0x0056C148; target_fn(ctx);\n'
        '}\n'
    )
    fn_058 = (
        'void func_006F5808(ppu_context* ctx) {\n'
        '    PPU_MM_SNAP\n'
        '    ctx->gpr[3] = vm_read64((uint32_t)ctx->gpr[3] + 0x10);\n'
        '}\n'
    )
    fn_051_loc = locals_prologue(fn_051)
    fn_058_loc = locals_prologue(fn_058)
    unscaled_sites = {
        '051': {'0056C0B0': (digest(fn_051), digest(fn_051_loc))},
        '058': {'006F5808': (digest(fn_058), digest(fn_058_loc))},
    }
    fixtures = {
        unit: (
            '#include "ppu_recomp.h"\n' + raw,
            '#include "ppu_recomp.h"\n#include "ppu_locals.h"\n' + loc,
        )
        for unit, (raw, loc) in {
            **step_fixtures,
            '051': (fn_051, fn_051_loc),
            '058': (step_fixtures['058'][0] + fn_058, step_fixtures['058'][1] + fn_058_loc),
        }.items()
    }

    with patch.object(frame_step, 'SITES', step_sites), \
            patch.object(menu_probe, 'STEP_SITES', step_sites), \
            patch.object(menu_probe, 'UNSCALED_SITES', unscaled_sites):
        for unit in sorted(fixtures):
            for retail in fixtures[unit]:
                base = frame_step.patch(retail, unit) if unit in step_sites else retail
                probed = menu_probe.patch(base, unit)
                assert probed.count(guarded_decls) == 1, unit
                assert menu_probe.patch(probed, unit) == probed, unit
                assert menu_probe.restore(probed, unit) == base, unit
                if unit in step_sites:
                    assert frame_step.restore(base, unit) == retail, unit
                    legacy_step = probed.replace(guarded_decls, menu_probe.DECLARATIONS)
                    unguarded_base = base
                    for address, (registers, *_) in step_sites[unit].items():
                        body = frame_step.find_function(probed, address)[0]
                        orig, sc = (frame_step.locals_form(t, body)
                                    for t in frame_step.step_lines(registers, address=address))
                        _, pr = (frame_step.locals_form(t, body)
                                 for t in frame_step.step_lines(registers, menu_probe.step_probe(address), address))
                        legacy_step = legacy_step.replace(menu_probe.macos_only(pr, orig), pr)
                        unguarded_base = unguarded_base.replace(menu_probe.macos_only(sc, orig), sc)
                    assert menu_probe.restore(legacy_step, unit) == unguarded_base, unit
                    assert menu_probe.patch(legacy_step, unit) == probed, unit
                legacy = probed.replace(guarded_decls, menu_probe.DECLARATIONS)
                for address in unscaled_sites.get(unit, ()):
                    body = frame_step.find_function(probed, address)[0]
                    snippets = (
                        (menu_probe.FLAG_DECL, menu_probe.FLAG_SAVE, menu_probe.FLAG_PROBE)
                        if address == '0056C0B0' else (menu_probe.CLOCK_PROBE,)
                    )
                    for snippet in snippets:
                        text = frame_step.locals_form(snippet, body) if address == '0056C0B0' else snippet
                        guarded = menu_probe.macos_only(text)
                        assert body.count(guarded) == 1, (unit, address, text)
                        legacy = legacy.replace(guarded, text)
                    if address == '006F5808':
                        r3_probe = frame_step.locals_form(menu_probe.CLOCK_PROBE, body)
                        if r3_probe != menu_probe.CLOCK_PROBE:
                            legacy_r3 = probed.replace(menu_probe.macos_only(menu_probe.CLOCK_PROBE), r3_probe)
                            assert menu_probe.restore(legacy_r3, unit) == base, (unit, address)
                            assert menu_probe.patch(legacy_r3, unit) == probed, (unit, address)
                assert menu_probe.restore(legacy, unit) == base, unit
                assert menu_probe.patch(legacy, unit) == probed, unit
                if ios_sdk:
                    assert preprocess_ios(probed) == preprocess_ios(retail), unit
                check_macos_syntax(probed)
                mutated = base.replace(' {\n', ' {\n    // Changed body.\n', 1)
                try:
                    menu_probe.patch(mutated, unit)
                except ValueError as error:
                    assert 'changed; review before adding menu probe' in str(error), error
                else:
                    raise AssertionError(f'unit {unit} hash mismatch accepted')

    vmx_unit = (
        '#include "ppu_recomp.h"\n'
        '#include "ppu_vmx.h"   /* exact VMX semantics (runtime/ppu/ppu_vmx.h) */\n'
        + fn_051
    )
    if ios_sdk:
        assert preprocess_ios(vmx_unit) == preprocess_ios('#include "ppu_recomp.h"\n' + fn_051)
    check_macos_syntax(vmx_unit)

    with tempfile.TemporaryDirectory(prefix='menu-probe-cli-', dir=ROOT) as folder:
        tmp = Path(folder)
        src = tmp / 'unit051.cpp'
        out = tmp / 'probed.cpp'
        restored = tmp / 'restored.cpp'
        src.write_text(fn_051)
        cli = [sys.executable, '-c',
               'import hashlib, sys, patch_menu_probe as m; '
               'm.UNSCALED_SITES["051"]["0056C0B0"] = (hashlib.sha256(open(sys.argv[1]).read().encode()).hexdigest(),); '
               'sys.argv = ["patch_menu_probe.py", *sys.argv[2:]]; m.main()']
        res = subprocess.run([*cli, str(src), '--unit', '051', '--input', str(src), '--output', str(out)],
                             cwd=ROOT / 'tools', capture_output=True, text=True, timeout=10)
        assert res.returncode == 0 and guarded_decls in out.read_text(), res
        res = subprocess.run([*cli, str(src), '--unit', '051', '--restore', '--input', str(out), '--output', str(restored)],
                             cwd=ROOT / 'tools', capture_output=True, text=True, timeout=10)
        assert res.returncode == 0 and restored.read_text() == fn_051, res
    if ios_sdk:
        print('PASS #459 menu probe guards, iOS preprocess, macOS syntax, restore, and migration on all 6 synthetic units')
    else:
        print('PASS #459 menu probe guards, macOS syntax, restore, and migration on all 6 synthetic units')
        print('SKIP: #459 menu probe iOS preprocess (no iPhoneOS SDK)')

    real_units = ('034', '038', '039', '051', '054', '058')
    if not all((ROOT / f'port/recompiled/ppu_recomp_{unit}.cpp').is_file() for unit in real_units):
        print('SKIP: #459 menu probe on the real lift (no local lift)')
        return
    for unit in real_units:
        lifted = (ROOT / f'port/recompiled/ppu_recomp_{unit}.cpp').read_text()
        for retail in (lifted, specialize_ppu_locals.generate_all(lifted)[0]):
            base = frame_step.patch(retail, unit) if unit in frame_step.SITES else retail
            probed = menu_probe.patch(base, unit)
            assert probed.count(guarded_decls) == 1, unit
            assert menu_probe.patch(probed, unit) == probed, unit
            assert menu_probe.restore(probed, unit) == base, unit
            if ios_sdk:
                assert preprocess_ios(probed) == preprocess_ios(retail), unit
    if ios_sdk:
        print('PASS #459 menu probe guards and iOS preprocess on all 6 real lifted units')
    else:
        print('PASS #459 menu probe guards and restore on all 6 real lifted units')
        print('SKIP: #459 menu probe iOS preprocess on the real lift (no iPhoneOS SDK)')


def test_menu_probe_missing_ios_sdk():
    for exc in (subprocess.CalledProcessError(1, ['xcrun']), FileNotFoundError('xcrun')):
        with patch.object(subprocess, 'check_output', side_effect=exc):
            assert find_ios_sdk() is None
    buf = io.StringIO()
    with patch.object(sys.modules[__name__], 'find_ios_sdk', return_value=None), \
            contextlib.redirect_stdout(buf):
        test_menu_probe_guards()
    out = buf.getvalue()
    assert 'PASS #459 menu probe guards, macOS syntax, restore, and migration on all 6 synthetic units' in out, out
    assert 'SKIP: #459 menu probe iOS preprocess (no iPhoneOS SDK)' in out, out
    print('PASS #466 menu probe skips iOS preprocess cleanly without iPhoneOS SDK')


def main():
    test_lift_ignore()
    test_export_cli()
    test_lift_lock()
    test_physics_patchers()
    test_menu_probe_guards()
    test_menu_probe_missing_ios_sdk()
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
        stub.write_text('#!/bin/sh\nprintf "<%s>\\n%s\\n" '
                        '"$MOTORSTORM_NATIVE_JOBS" "$PS3RECOMP_MSL_CACHE"\n')
        stub.chmod(0o755)
        env = dict(os.environ, HOME=str(root), MOTORSTORM_BIN=str(stub),
                   MOTORSTORM_LOG=str(root / 'launch.log'))
        env.pop('PS3RECOMP_MSL_CACHE', None)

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
            cache = root / 'fake-build/CMakeCache.txt'
            cache.parent.mkdir()
            stamp.write_bytes(lift_motorstorm_jobs.source_fingerprint(root / 'vendor/ps3recomp'))
            for extra in ('-DSPU_DIR=/other/lift', '-D SPU_DIR:PATH=/other/lift'):
                result = build(extra=extra)
                assert result.returncode == 1 and not result.stdout and 'SPU_DIR' in result.stderr, result
            for value in ('/other/lift', ''):
                cache.write_text(f'SPU_DIR:PATH={value}\n')
                result = build()
                assert result.returncode == 1 and not result.stdout and 'SPU_DIR' in result.stderr, result
            assert build(extra='--fresh').returncode == 42
            cache.write_text(f'SPU_DIR:PATH={spu}\n')
            assert build().returncode == 42
            cache.unlink()
            print('PASS #245 rejects 4 SPU overrides and accepts 2 default configurations')

            checkout_link = root / 'checkout-link'
            checkout_link.symlink_to(root, target_is_directory=True)
            (port / 'CMakeLists.txt').write_text(
                'cmake_minimum_required(VERSION 3.16)\n'
                'project(MotorStormRecomp NONE)\n'
                'set(SPU_DIR "${CMAKE_CURRENT_SOURCE_DIR}/spu" CACHE PATH "SPU lift")\n')
            (tools / 'macos_runtime_options.cmake').write_text('')
            for attempt in (1, 2):
                result = run('sh', str(checkout_link / 'tools/build_macos_1080p60.sh'),
                             PATH=os.environ['PATH'], BUILD_DIR='real-build',
                             PS3RECOMP_DIR='', EXTRA_CMAKE_ARGS='')
                assert result.returncode == 0, (attempt, result.stderr)
            print('PASS #245 configures twice through a checkout symlink with real CMake')

            saved_spu = port / 'spu-backup'
            previous_spu = port / 'spu.previous'
            previous_spu.mkdir()
            (previous_spu / 'keep').touch()
            inventory = spu / 'inventory.json'
            stamp.unlink()
            (spu / 'keep').touch()
            for layout in ('missing inventory', 'invalid inventory', 'symlink'):
                if layout == 'invalid inventory':
                    inventory.write_text('invalid JSON')
                if layout == 'symlink':
                    spu.rename(saved_spu)
                    spu.symlink_to(saved_spu, target_is_directory=True)
                result = build()
                assert_stamp_rejected(result, lift_motorstorm_jobs.STAMP_NAME)
                assert 'move port/spu to an unused path before retrying' in result.stderr, result
                assert 'If port/spu.previous exists, move it to an unused path before retrying' in result.stderr, result
                assert (spu / 'keep').is_file()
                assert (previous_spu / 'keep').is_file()
            stamp.write_bytes(lift_motorstorm_jobs.source_fingerprint(root / 'vendor/ps3recomp'))
            result = run('python3', 'tools/lift_motorstorm_jobs.py')
            assert result.returncode == 1 and 'is a symlink' in result.stderr, result
            assert spu.is_symlink() and (saved_spu / stamp.name).is_file()
            spu.unlink()
            saved_spu.rename(spu)
            print('PASS #246 gives recovery guidance for 3 layouts and preserves the symlink target and spu.previous')

            executable = root / lift_motorstorm_jobs.EBOOT
            executable.parent.mkdir(parents=True)
            valid_stamp = stamp.read_bytes()
            for mode in ((), ('--jobs-only',)):
                for data in (None, b'unsupported executable'):
                    if data is not None:
                        executable.write_bytes(data)
                    result = run('python3', 'tools/lift_motorstorm_jobs.py', *mode)
                    assert result.returncode == 1, result
                    reason = 'FileNotFoundError' if data is None else 'Unsupported MotorStorm executable'
                    assert reason in result.stderr and stamp.read_bytes() == valid_stamp, result
                executable.unlink()
            print('PASS #247 preserves the stamp for 4 invalid executable and lift mode combinations')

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

            def finish_lift(sdk, output, data, lock_fd):
                assert sdk == custom and output == spu and data == b'test' and not stamp.exists()

            def run_lift(lift, *mode):
                with patch.dict(os.environ, PS3RECOMP_DIR=str(custom)), \
                        patch.object(sys, 'argv', ['lift_motorstorm_jobs.py', *mode]), \
                        patch.object(lift_motorstorm_jobs, 'read_game', return_value=b'test'), \
                        patch.object(lift_motorstorm_jobs, 'lift_spu', lift), \
                        patch.object(lift_motorstorm_jobs, 'lift_jobs', lift):
                    lift_motorstorm_jobs.main()

            for error in (subprocess.CalledProcessError(1, ['lifter']), KeyboardInterrupt()):
                run_lift(finish_lift)
                assert build(custom).returncode == 42

                def abort_lift(sdk, output, data, lock_fd):
                    finish_lift(sdk, output, data, lock_fd)
                    raise error

                try:
                    run_lift(abort_lift)
                except type(error):
                    assert not stamp.exists()
                    assert_stamp_rejected(build(custom), lift_motorstorm_jobs.STAMP_NAME)
                else:
                    raise AssertionError('Lift unexpectedly succeeded')
            run_lift(finish_lift)
            run_lift(finish_lift, '--jobs-only')
            assert not stamp.exists()
            print('PASS #247 removes the stamp before generation in both lift modes')
        print('PASS #221 SPU stamp rejects missing, stale, failed, and interrupted lifts')
        print('PASS #225 SDK default, environment path, and explicit override')

        for path in ('tools/macos_runtime_options.cmake', 'docs/ARCHITECTURE.md'):
            assert 'sh tools/analyze_game.sh --macos' in (ROOT / path).read_text(), path
        print('PASS #249 uses the stamped lift command in both instructions')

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
        manifest.write_text('{"MOTORSTORM_NATIVE_JOBS":"1", '
                            '"PS3RECOMP_MSL_CACHE":"${ROOT}/logs/msl-translation-cache"}')
        shared_cache = root / 'Library/Caches/MotorStormRecomp/msl-translation-cache'
        for value in ('', '0', '1'):
            result = run('sh', 'tools/play-1080p60.command', MOTORSTORM_NATIVE_JOBS=value)
            assert result.returncode == 0, result
            assert (root / 'launch.log').read_text() == f'<{value}>\n{shared_cache}\n'
        print('PASS #144 WWS registration requires exactly 1 and runs once')
        assert shared_cache.is_dir() and (root / 'logs').is_dir()
        assert not (root / 'logs/msl-translation-cache').exists()
        override_cache = root / 'custom shader cache'
        for value in (str(override_cache), ''):
            result = run('sh', 'tools/play-1080p60.command', PS3RECOMP_MSL_CACHE=value)
            assert result.returncode == 0, result
            assert (root / 'launch.log').read_text() == f'<1>\n{value}\n'
        assert override_cache.is_dir()
        print('PASS #96 launcher shares the shader cache by default and preserves overrides')


if __name__ == '__main__':
    main()
