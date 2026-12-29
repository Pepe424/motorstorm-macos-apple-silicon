#!/usr/bin/env python3
"""Differential tests of the exact four production PPU bodies and the pass.

The bounded trace test mocks guest memory and callees to explore control flow;
it compares every memory operation and the complete context at opaque calls
and normal returns. Callees deliberately clobber nonvolatile registers too.
The copy test separately uses real production memory helpers and complete
memory/context comparisons. Host timings are not iPhone FPS measurements.
"""
import argparse
import os
from pathlib import Path
import re
import resource
import subprocess
import tempfile
from unittest.mock import patch
import specialize_ppu_locals as p

MOCK = r'''
void ms_step(unsigned);
uint64_t ms_read(unsigned, uint64_t);
void ms_write(unsigned, uint64_t, uint64_t);
void ms_raw_load(void*, uint64_t);
void ms_raw_store(uint64_t, const void*);
uint64_t ms_timebase();
#undef vm_read8
#undef vm_read16
#undef vm_read32
#undef vm_read64
#define vm_read8(a) ((uint8_t)ms_read(1,a))
#define vm_read16(a) ((uint16_t)ms_read(2,a))
#define vm_read32(a) ((uint32_t)ms_read(4,a))
#define vm_read64(a) ms_read(8,a)
#define vm_write8(a,v) ms_write(1,a,(uint8_t)(v))
#define vm_write32(a,v) ms_write(4,a,(uint32_t)(v))
#define vm_write64(a,v) ms_write(8,a,(uint64_t)(v))
#define vm_raw_ld16(d,a) ms_raw_load(d,a)
#define vm_raw_st16(a,s) ms_raw_store(a,s)
#undef VM_RAW_ST
#define VM_RAW_ST(T,a,v) do { T ms_v=(T)(v); for (unsigned ms_i=0; ms_i<sizeof(T);++ms_i) ms_write(1,(a)+ms_i,((uint8_t*)&ms_v)[ms_i]); } while(0)
#define ppu_timebase_now ms_timebase
'''

SYNTHETIC = '''        uint64_t _cs_31 = ctx->gpr[31];
        ctx->gpr[31] = ctx->gpr[3];
        ctx->gpr[4] += 7;
        ctx->ctr = (ctx->gpr[5] & 7) + 1;
loc_00001000:
        ctx->gpr[4] += ctx->gpr[31];
        ctx->fpr[3] = ppu_fadd(ctx->fpr[3], ctx->fpr[1]);
        { uint64_t* d = (uint64_t*)&ctx->vr[3]; d[0] ^= ctx->gpr[4]; }
        if (--ctx->ctr) goto loc_00001000;
        if (ctx->gpr[6] & 1) return;
        if (ctx->gpr[6] & 2) { func_00002000(ctx); DRAIN_TRAMPOLINE(ctx); }
        ctx->gpr[7] = ctx->gpr[31] + ctx->gpr[4];
        switch (ctx->gpr[6] & 12) { case 0: goto loc_00001010; case 4: ctx->gpr[9] = 42; break; default: ctx->gpr[10]++; }
        ctx->gpr[8] = ppc_srad(&ctx->xer, ctx->gpr[7], 3);
loc_00001010:
        if (ctx->gpr[6] & 16) { g_trampoline_fn = (void(*)(void*))func_00002000; return; }
        ctx->gpr[31] = _cs_31;
        lv2_syscall(ctx);
        ctx->gpr[7] += ctx->gpr[31];
        return;
'''


def registry_for(*addresses):
    rows = ''.join(f'    {{ 0x{a}ULL, func_{a}, "func_{a}" }},\n' for a in addresses)
    return ('const func_entry function_table[] = {\n' + rows + '    { 0, NULL, NULL }\n};\n'
            + f'const uint64_t function_table_count = {len(addresses)};\n')


def generate_liveness_tests(work):
    units = {
        '000': {
            '0000E100': '''    ctx->gpr[8] = 42;
    ctx->gpr[7] = 0;
    ctx->gpr[9] = 11;
    ctx->fpr[0] = 2.0;
    ctx->ctr = 7;
    ctx->vr[0].d[0] = 87;
    func_0000E200(ctx);
    DRAIN_TRAMPOLINE(ctx);
    ctx->gpr[3] = ctx->gpr[10] + ctx->gpr[31];
    ctx->gpr[9] = 13;
    ctx->fpr[0] = 4.0;
    ctx->ctr = 9;
    return;
''',
            '0000E110': '''    ctx->gpr[8] = 51;
    func_0000E410(ctx);
    DRAIN_TRAMPOLINE(ctx);
    return;
''',
            '0000E120': '''    ctx->fpr[0] = 0.0;
    ctx->ctr = 7;
    func_0000E430(ctx);
    DRAIN_TRAMPOLINE(ctx);
    return;
''',
            '0000E600': '''    { uint64_t _a = ctx->gpr[3], _r = _a + 1; \
ctx->xer = (ctx->xer & ~(1u << 29)) | ((_r < _a) ? (1u << 29) : 0u); }
    { uint32_t cr_val = 2u | ((ctx->xer >> 31) & 1u); ctx->cr = (ctx->cr & ~(0xFu << 28)) | (cr_val << 28); }
    ctx->cr = (ctx->cr & ~0x0F000000u) | ((ctx->fpscr >> 4) & 0x0F000000u);
    ctx->cr = (ctx->cr & 0xFF0000FFu) | ((uint32_t)ctx->gpr[4] & 0x00FFFF00u);
    { uint32_t _c6 = 8; ctx->cr = (ctx->cr & ~0xF0u) | (_c6 << 4); }
    func_0000E610(ctx);
    DRAIN_TRAMPOLINE(ctx);
    ctx->gpr[7] = ctx->cr & 0x0000000Fu;
    { uint64_t ca = (ctx->xer >> 29) & 1; \
uint64_t a = ~ctx->gpr[3], b = ctx->gpr[4]; \
uint64_t s1 = a + b; uint64_t co = (s1 < a); \
uint64_t result = s1 + ca; co |= (result < s1); \
ctx->xer = (ctx->xer & ~(1u << 29)) | ((uint32_t)co << 29); ctx->gpr[8] = result; }
    ctx->gpr[9] = ppc_sraw(&ctx->xer, (int32_t)ctx->gpr[3], 3);
    ctx->gpr[10] = (ctx->xer >> 29) & 1;
    { int _sc = ctx->gpr[3] != 0; ctx->cr = (ctx->cr & ~(0xFu << 28)) | (_sc ? (2u << 28) : 0u) | ((ctx->xer >> 31) << 28); }
    return;
''',
            '0000E630': '''    ctx->cr = (ctx->cr & 0x0FFFF0FFu) | ((uint32_t)ctx->gpr[3] & 0xF0000F00u);
    { uint64_t _a = ctx->gpr[4], _r = _a + 1; \
ctx->xer = (ctx->xer & ~(1u << 29)) | ((_r < _a) ? (1u << 29) : 0u); }
    func_0000E640(ctx);
    DRAIN_TRAMPOLINE(ctx);
    ctx->cr = (ctx->cr & 0xFFFFF0FFu) | ((uint32_t)ctx->gpr[3] & 0x00000F00u);
    return;
''',
        },
        '001': {
            '0000E200': '''    g_trampoline_fn = (void(*)(void*))func_0000E204;
    return;
''',
            '0000E204': '''    ctx->gpr[6] = 17;
    g_trampoline_fn = (void(*)(void*))func_0000E300;
    return;
''',
            '0000E300': '''    if (ctx->gpr[7]) { func_0000E200(ctx); DRAIN_TRAMPOLINE(ctx); }
    ctx->gpr[10] = ctx->gpr[8] + (ctx->gpr[6] - 17);
    ctx->gpr[9] = 5;
    ctx->fpr[0] = 3.0;
    ctx->ctr = 8;
    ctx->gpr[31] = 123;
    vm_write32(0xE300, ctx->vr[0].d[0]);
    return;
''',
        },
        '083': {
            '0000E410': '''    func_0000E420(ctx);
    DRAIN_TRAMPOLINE(ctx);
    ms_nonlocal_exit(ctx);
    return;
''',
        },
        '002': {
            '0000E420': '''    ctx->gpr[9] = ctx->gpr[8] + 1;
    ctx->fpr[0] = -0.0;
    return;
''',
            '0000E430': '''    ctx->fpr[1] = (float)ctx->fpr[0] + 1.0f;
    ctx->gpr[11] = ctx->ctr;
    return;
''',
            '0000E510': '''    ctx->gpr[8] = 71;
    ps3_hle_call(0xE510u, ctx);
    DRAIN_TRAMPOLINE(ctx);
    ctx->gpr[8] = 72;
    uint32_t _t = 0xE510u;
    ps3_indirect_call_to(ctx, _t);
    DRAIN_TRAMPOLINE(ctx);
    ctx->gpr[8] = 73;
    lv2_syscall(ctx);
    return;
''',
            '0000E520': '''    ctx->gpr[3] = ctx->gpr[8];
    ctx->gpr[4] = ppu_timebase_now();
    return;
''',
            '0000E610': '''    ctx->gpr[5] = ctx->cr;
    vm_write32(ctx->gpr[14] + 8, ctx->gpr[5]);
    if ((ctx->cr >> 25) & 1) ctx->gpr[6] = 42;
    { uint32_t _c = 4u | ((ctx->xer >> 31) & 1u); ctx->cr = (ctx->cr & 0x0FFFFFFFu) | (_c << 28); }
    ctx->cr = (ctx->cr & 0xFFFFFFF0u) | ((uint32_t)ctx->gpr[4] & 0x0000000Fu);
    return;
''',
            '0000E640': '''    ctx->gpr[5] = ctx->cr & 0xF0000000u;
    ctx->gpr[6] = (ctx->xer >> 29) & 1;
    return;
''',
            '0000E650': '''    ctx->gpr[5] = ctx->cr & 0xF0000000u;
    ctx->gpr[6] = (ctx->xer >> 29) & 1;
    ctx->gpr[7] = ppu_timebase_now();
    return;
''',
        },
    }
    table = registry_for('0000E100', '0000E110', '0000E120', '0000E510', '0000E520',
                         '0000E600', '0000E630', '0000E650', '0000E700', '0000E720')
    units['000'].update({
        '0000E700': '''    vm_raw_ld16(&ctx->vr[0], 0);
    vm_raw_ld16(&ctx->vr[4], 0);
    vm_raw_ld16(&ctx->vr[19], 16);
    vm_raw_ld16(&ctx->vr[20], 32);
    func_0000E710(ctx);
    DRAIN_TRAMPOLINE(ctx);
    vm_raw_ld16(&ctx->vr[19], 64);
    vm_raw_st16(80, &ctx->vr[19]);
    vm_raw_st16(96, &ctx->vr[20]);
    return;
''',
        '0000E710': '''    ppu_vperm(&ctx->vr[0], &ctx->vr[0], &ctx->vr[20], &ctx->vr[1]);
    vm_raw_st16(16, &ctx->vr[0]);
    vmx_vaddfp(&ctx->vr[0], &ctx->vr[0], &ctx->vr[3], ctx->vscr);
    vm_raw_st16(48, &ctx->vr[0]);
    { uint32_t lane = 0; memcpy(&ctx->vr[4], &lane, 4); }
    vm_raw_st16(112, &ctx->vr[4]);
    vm_raw_ld16(&ctx->vr[20], 64);
    return;
''',
        '0000E720': ''.join(f'    ctx->gpr[3] ^= ctx->vr[{n}].d[0];\n' for n in range(20))
                   + '    ctx->gpr[7] = ppu_timebase_now();\n    return;\n',
    })
    units['000'].update({
        '0000E800': '''    ctx->gpr[20] += 2;
    func_0000E810(ctx);
    DRAIN_TRAMPOLINE(ctx);
    ctx->gpr[3] = ctx->gpr[20] + ctx->gpr[21];
    func_0000E820(ctx);
    DRAIN_TRAMPOLINE(ctx);
    ctx->gpr[4] = ctx->gpr[20] + ctx->gpr[21] + ctx->gpr[22];
    ctx->fpr[1] = ctx->fpr[14];
    vm_raw_st16(128, &ctx->vr[20]);
    return;
''',
        '0000E810': '''    uint64_t _cs_20 = ctx->gpr[20];
    ctx->gpr[20] = 90;
    ctx->gpr[21] = 30;
    ctx->gpr[20] = _cs_20;
    return;
''',
        '0000E820': '''    if (ctx->gpr[7]) return;
    g_trampoline_fn = (void(*)(void*))func_0000E830;
    return;
''',
        '0000E830': '''    func_0000E840(ctx);
    DRAIN_TRAMPOLINE(ctx);
    ctx->gpr[22] = 50;
    return;
''',
        '0000E840': '''    ctx->gpr[21] = 40;
    ctx->gpr[7] = ppu_timebase_now();
    return;
''',
        '0000E850': '''    uint64_t _cs_21 = vm_read64(ctx->gpr[1] + 0x28);
    ctx->gpr[21] = _cs_21;
    g_trampoline_fn = (void(*)(void*))func_0000E830;
    return;
''',
        '0000E860': '    ctx->gpr[21] = vm_read64(ctx->gpr[12] + -0x58);\n    return;\n',
        '0000E870': '    ms_nonlocal_exit(ctx);\n    return;\n',
        '0000E880': '    ps3_indirect_call(ctx);\n    return;\n',
        '0000E890': '''    ps3_hle_call(0xE510u, ctx);
    DRAIN_TRAMPOLINE(ctx);
    return;
''',
        '0000E8A0': '    lv2_syscall(ctx);\n    return;\n',
        '0000E8B0': '    func_0000EFFF(ctx);\n    return;\n',
    })
    fallback_calls = ['func_' + a + '(ctx)' for a in
                      ('0000E850', '0000E860', '0000E870', '0000E880', '0000E890',
                       '0000E8A0', '0000E8B0', '0000EFFF', '0000E410')]
    fallback_calls += ['ps3_indirect_call(ctx)', 'ps3_indirect_call_to(ctx, 0xE510u)',
                       'ps3_hle_call(0xE510u, ctx)']
    fallback_calls += ['if (ctx->gpr[7]) func_0000E810(ctx); else func_0000E820(ctx)']
    units['000']['0000E8C0'] = (
        ''.join(f'    {call};\n    DRAIN_TRAMPOLINE(ctx);\n' for call in fallback_calls)
        + '    lv2_syscall(ctx);\n'
        + ''.join(f'    ctx->gpr[3] ^= ctx->gpr[{n}];\n' for n in range(14, 32))
        + '    return;\n')
    inputs = {}
    for unit, bodies in units.items():
        path = work / f'ppu_recomp_{unit}.cpp'
        path.write_text(''.join(f'void func_{a}(ppu_context* ctx) {{\n{body}}}\n'
                                for a, body in bodies.items()))
        inputs[unit] = path
    result = p.generate_program(inputs, table, work / 'live')
    counts = result['scalar_writebacks']
    assert all(counts[kind]['dropped'] for kind in ('GPR', 'FPR', 'CTR', 'CR')), counts
    assert not (work / 'live/ppu_recomp_083.cpp').exists()
    live = (work / 'live/ppu_recomp_000.cpp').read_text()
    first = p.body(live, '0000E100')
    assert 'ctx->gpr[8] = r8;' in first and 'ctx->gpr[9] = r9;' not in first.split('func_0000E200(ctx);')[0]
    assert first.index('DRAIN_TRAMPOLINE(ctx);') < first.index('r31 = ctx->gpr[31];', first.index('func_0000E200(ctx);'))
    assert 'ctx->vr[0] = v0;' in first
    before_call, after_call = p.body(live, '0000E700').split('func_0000E710(ctx);')
    assert all(f'ctx->vr[{n}] = v{n};' in before_call for n in (0, 4, 20))
    assert 'ctx->vr[19] = v19;' not in before_call
    assert after_call.index('DRAIN_TRAMPOLINE(ctx);') < after_call.index('v20 = ctx->vr[20];')
    assert result['vector_writebacks']['VR']['dropped'] > 0
    _, direct, tail = p.body(live, '0000E800').split('DRAIN_TRAMPOLINE(ctx);')
    for continuation in (direct, tail):
        assert 'r20 = ctx->gpr[20];' not in continuation
        assert 'r21 = ctx->gpr[21];' in continuation
        assert 'f14 = ctx->fpr[14];' in continuation and 'v20 = ctx->vr[20];' in continuation
    assert 'r22 = ctx->gpr[22];' not in direct and 'r22 = ctx->gpr[22];' in tail
    fallback = p.body(live, '0000E8C0')
    for n in range(14, 32):
        assert fallback.count(f'r{n} = ctx->gpr[{n}];') == len(fallback_calls) + 2
    reloads = result['nonvolatile_gpr_reloads']
    assert reloads['candidate'] == reloads['kept'] + reloads['dropped']
    assert reloads['dropped'] >= 3, reloads
    copy = int(p.NATIVE_COPY, 16)
    assert p.solve_nvout({copy: {'sites': [], 'nvout': 0}})[copy] == p.nv.ALL_NVG
    flags = p.body(live, '0000E600')
    before_call, after_call = flags.split('func_0000E610(ctx);')
    assert before_call.count('ctx->cr = (ctx->cr & ~0xFFFFFFF0u)') == 1
    assert 'cr7 = ctx->cr & 0xFu;' in after_call and 'xca = ctx->xer & 0x20000000u;' in after_call
    narrow = p.body(live, '0000E630').split('func_0000E640(ctx);')[0]
    assert 'ctx->cr = (ctx->cr & ~0xF0000000u)' in narrow, narrow
    fallback, summary = p.rewrite_body(
        'ctx->gpr[3] = ctx->cr & 0x10000000u;\nctx->gpr[4] = (ctx->xer >> 29) & 1;\nreturn;\n',
        '0000E660', {}, live=True)
    assert summary['flag_merges'] is None and summary['in'][0] & p.nv.FLAGS == p.nv.FLAGS
    assert 'uint32_t cr = ctx->cr;' in fallback and 'uint32_t xer = ctx->xer;' in fallback
    boundary = p.body((work / 'live/ppu_recomp_002.cpp').read_text(), '0000E510')
    assert boundary.count('ctx->gpr[8] = r8;') == 3, boundary
    opaque, unknown_tail = p.opaque_summary(
        'register_callback(&func_0000E420);\ng_trampoline_fn = callback;')
    assert unknown_tail and opaque['in'] == (p.nv.ALLC, ((('C', 0xE420), p.nv.ALLC),))
    verify = p.generate_program(inputs, table, work / 'verify', verify=True)
    assert verify['scalar_writebacks'] == counts
    assert verify['vector_writebacks'] == result['vector_writebacks']
    assert verify['nonvolatile_gpr_reloads'] == reloads

    solve = p.nv.solve

    def wrong_mask(*args, **kwargs):
        needs = solve(*args, **kwargs)
        needs[0xE100][0] &= ~p.nv.CBIT['g', 8]
        needs[0xE120][0] &= ~(p.nv.CBIT['f', 0] | p.nv.CBIT['s', 'ctr'])
        needs[0xE630][0] &= ~(p.nv.CBIT['c', 0] | p.nv.XCA)
        needs[0xE700][0] &= ~p.nv.CBIT['v', 0]
        return needs

    with patch.object(p.nv, 'solve', wrong_mask):
        p.generate_program(inputs, table, work / 'wrong', verify=True)
    wrong = (work / 'wrong/ppu_recomp_000.cpp').read_text()
    assert 'PPU_NV_POISON_G(8);' in wrong
    assert 'PPU_NV_POISON_F(0);' in wrong and 'PPU_NV_POISON_S(ctr);' in wrong
    assert 'PPU_NV_POISON_V(0);' in wrong
    for bad_table in (registry_for('0000E100', '0000E100'), registry_for('0000FFFF')):
        try:
            p.generate_program(inputs, bad_table, work / 'rejected')
        except ValueError as error:
            assert 'duplicate registry row' in str(error) or 'Unaccounted entry addresses' in str(error)
        else:
            raise AssertionError('Accepted malformed entry inventory')

    addresses = [a for bodies in units.values() for a in bodies]
    lifted = (p.ROOT / 'port/recompiled/ppu_recomp_075.cpp').read_text()
    sraw = re.search(r'^static inline int64_t ppc_sraw\([^\n]*\n.*?^}', lifted, re.M | re.S)
    code = ['#include "ppu_locals.h"', sraw[0]]
    for mode in ('reference', 'live', 'verify', 'wrong'):
        code.extend(f'void {mode}_{a}(ppu_context*);' for a in addresses)
        code.append(f'void {mode}_0000EFFF(ppu_context* ctx) {{ ms_nonlocal_exit(ctx); }}')
        for unit, original in inputs.items():
            path = original if mode == 'reference' or unit == '083' else work / mode / original.name
            code.append(re.sub(r'\bfunc_(0000E[0-9A-F]{3})\b', rf'{mode}_\1', path.read_text()))
    (work / 'liveness.inc').write_text('\n'.join(code))


def test_vector_classifier():
    v0, v1, v2 = (p.nv.CBIT['v', n] for n in range(3))
    for statement, reads, dirty, kills_v0 in (
        ('ppu_vperm(&ctx->vr[0], &ctx->vr[1], &ctx->vr[2], &ctx->vr[0]);', v0 | v1 | v2, v0, True),
        ('vm_raw_ld16(&ctx->vr[0], 0);', 0, v0, True),
        ('vm_raw_st16(0, &ctx->vr[0]);', v0, 0, False),
        ('vmx_vaddfp(&ctx->vr[0], &ctx->vr[1], &ctx->vr[2], ctx->vscr);', v1 | v2, v0, True),
        ('vmx_vaddfp(&ctx->vr[0], &ctx->vr[0], &ctx->vr[2], ctx->vscr);', v0 | v2, v0, True),
        ('ctx->vr[0].d[0] = 4;', v0, v0, False),
        ('memcpy(&ctx->vr[0], &ctx->vr[1], 4);', v0 | v1, v0, False),
        ('memcpy(&ctx->vr[0], &ctx->vr[1], 16);', v1, v0, True),
        ('{ uint64_t* d = (uint64_t*)&ctx->vr[0]; d[0] ^= 4; }', v0, v0, False),
    ):
        _, summary = p.rewrite_body(statement + '\nreturn;\n', '0000E730', {}, live=True)
        assert summary['in'][0] == reads and summary['sites'][0][1] == dirty, statement
        # A partial write must also pass through any future demand for untouched bits.
        assert bool(dict(summary['in'][1]).get(('R',), 0) & v0) != kills_v0, statement
    for statement in (
        'uint64_t* d = (uint64_t*)&ctx->vr[0];\nd[0] = 4;',
        '{ uint64_t* d = (uint64_t*)&ctx->vr[0]; escaped = &d[0]; }',
        'memcpy(escaped = &ctx->vr[0], &ctx->vr[1], 4);',
        'vmx_vunknown(&ctx->vr[0]);',
    ):
        try:
            p.rewrite_body(statement + '\nreturn;\n', '0000E730', {}, live=True)
        except ValueError as error:
            assert 'Unreviewed' in str(error) or 'unreviewed vector address use' in str(error), error
        else:
            raise AssertionError(f'Accepted unreviewed vector use: {statement}')
    print('PASS vector classifier: helper roles, aliased sources, partial writes and escaped aliases')


def test_program_lift(work, common):
    from specialize_counting_wait import generate as counting_wait
    from patch_detail_distance import patch as detail_distance
    from patch_fifo_pack import patch as fifo_pack
    from patch_fov import patch as fov

    recomp = p.ROOT / 'port/recompiled'
    inputs = {f'{i:03d}': recomp / f'ppu_recomp_{i:03d}.cpp' for i in range(96)}
    original_copy = inputs['091'].read_text()
    table = (recomp / 'ppu_recomp_table.cpp').read_text()
    for unit, hook in [('035', fov), ('060', detail_distance), ('083', counting_wait), ('091', fifo_pack)]:
        source = inputs[unit].read_text()
        inputs[unit] = work / inputs[unit].name
        inputs[unit].write_text(hook(source))
    out = work / 'all'
    overlays = p.program_overlays(recomp, True, False)
    result = p.generate_program(inputs, table, out, overlays=overlays, keep_fifo_pack=True)
    verify_out = work / 'all_verify'
    verified = p.generate_program(inputs, table, verify_out, verify=True, overlays=overlays, keep_fifo_pack=True)
    assert verified == {**result, 'mode': 'verify'}
    for mode, directory in [('live', out), ('verify', verify_out)]:
        for unit in ('002', '075', '079', '091', '092'):
            subprocess.run([*common, '-fsyntax-only', str(directory / f'ppu_recomp_{unit}.cpp')], check=True)
            print(f'PASS whole-program {mode} unit {unit} syntax', flush=True)
    assert result['units'] == len(list(out.glob('ppu_recomp_*.cpp'))) == 95, result
    assert result['converted'] >= p.MIN_CONVERTED * (result['converted'] + result['kept']), result
    copy = (out / inputs['091'].name).read_text()
    assert 'if (!ms_native_copy_00D18624(ctx)) ms_lifted_00D18624(ctx);' in p.body(copy, p.NATIVE_COPY)
    fifo_source = inputs['091'].read_text()
    for address in p.FIFO_PACK:
        assert p.body(copy, address) == p.body(fifo_source, address)
    assert 'func_0007F734_keep(ctx,' in (out / inputs['002'].name).read_text()
    # Exercise the same conservative copy body with the downstream wrapper off.
    copy_input = work / 'ppu_recomp_091.cpp'
    address = p.NATIVE_COPY
    original = p.body(original_copy, address)
    copy_input.write_text(f'void func_{address}(ppu_context* ctx) {{\n{original}}}\n')
    p.generate_program({'091': copy_input}, registry_for(address), work / 'no_copy',
                       overlays=p.program_overlays(recomp, False, False))
    no_copy = (work / 'no_copy' / copy_input.name).read_text()
    assert p.body(no_copy, address) == p.rewrite(p.lower_stack(original), address, {})
    print(f"PASS whole-program lift: {result['units']} units, "
          f"{result['converted']}/{result['converted'] + result['kept']} converted, native copy on/off")


def generate_tests(work):
    entries, calls = [], {'00002000'}
    for unit, selected in p.FUNCTIONS.items():
        source = (p.ROOT / f'port/recompiled/ppu_recomp_{unit}.cpp').read_text()
        p.generate(source, unit)  # Production guards must also pass.
        prelude = source[:p.FUNCTION.search(source).start()]
        bodies = [(address, p.body(source, address)) for address in selected]
        if unit == '091':
            bodies.append(('00001000', SYNTHETIC))
        code = prelude + '\n' + MOCK + '\nvoid func_00002000(ppu_context*);\n'
        for address, original in bodies:
            calls.update(re.findall(r'\bfunc_([0-9A-F]{8})\b', original))
            optimized = p.rewrite(original, address, {})
            for name, body in [('reference', original), ('candidate', optimized)]:
                # Test-only instruction budget, identical in both forms.
                body = re.sub(r'^(loc_([0-9A-F]{8}):)', r'\1 ms_step(0x\2);', body, flags=re.M)
                code += f'void {name}_{address}(ppu_context* ctx) {{\n{body}}}\n'
            entries.append(address)
        (work / f'trace_{unit}.cpp').write_text(code)
    (work / 'entries.inc').write_text('\n'.join(
        f'void reference_{a}(ppu_context*); void candidate_{a}(ppu_context*);' for a in entries)
        + '\nstatic const Entry entries[] = {\n' + '\n'.join(
        f'{{0x{a}, reference_{a}, candidate_{a}}},' for a in entries) + '\n};\n'
        + '\n'.join(f'void func_{a}(ppu_context* c) {{ ms_call(c, 0x{a}); }}' for a in sorted(calls)))
    # Production copy loop, no mocked memory and no injected step calls.
    source = (p.ROOT / 'port/recompiled/ppu_recomp_091.cpp').read_text()
    original = p.body(source, '00D18624')
    (work / 'copy.inc').write_text(source[:p.FUNCTION.search(source).start()]
        + '\nstatic __attribute__((noinline)) void reference_copy(ppu_context* ctx) {\n'
        + original + '}\nstatic __attribute__((noinline)) void candidate_copy(ppu_context* ctx) {\n'
        + p.rewrite(original, '00D18624') + '}\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--thinlto', action='store_true')
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    if not (p.ROOT / "port/recompiled").exists():
        print("SKIP: no local lift (port/recompiled)")
        return
    os.environ.setdefault('DEVELOPER_DIR', '/Applications/Xcode.app/Contents/Developer')
    with tempfile.TemporaryDirectory(prefix='motorstorm-ppu-locals-') as folder:
        work = args.output or Path(folder)
        work.mkdir(parents=True, exist_ok=True)
        generate_tests(work)
        test_vector_classifier()
        generate_liveness_tests(work)
        common = ['clang++', '-O2', '-std=gnu++20', '-fno-strict-aliasing', '-fwrapv',
                  '-ffp-contract=off', '-UNDEBUG', '-w', '-DMOTORSTORM_NEON_ARITHMETIC=1',
                  '-include', str(p.ROOT / 'port/ppu_vmx_neon.h')]
        if args.sanitize:
            common += ['-g', '-fsanitize=address,undefined']
        if args.thinlto:
            common += ['-flto=thin']
        for include in (work, p.ROOT/'port/recompiled', p.ROOT/'port',
                        p.ROOT/'vendor/ps3recomp/runtime/ppu', p.ROOT/'vendor/ps3recomp/runtime/memory',
                        p.ROOT/'vendor/ps3recomp/include'):
            common += ['-I' + str(include)]
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
        for name, sources in [('trace', sorted(work.glob('trace_*.cpp'))), ('copy', [])]:
            binary = work / name
            subprocess.run([*common, *map(str, sources), str(p.ROOT / f'port/tests/test_ppu_locals_{name}.cpp'),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
            if name == 'trace':
                wrong = subprocess.run([str(binary), '--wrong-mask'], capture_output=True, text=True)
                assert wrong.returncode == 1 and wrong.stderr.splitlines() == [
                    'poison reached r8 at guest PC 0000E300',
                    'poison reached f0 and ctr at guest PC 0000E430',
                    'poison reached CR0 and XER CA in both polarities at guest PC 0000E640',
                    'poison reached both v0 halves at guest PC 0000E710',
                ], wrong
                print('PASS wrong liveness mask: ' + '; '.join(wrong.stderr.splitlines()), flush=True)
                mismatch = subprocess.run([str(binary), '--verify-mismatch'], capture_output=True, text=True)
                assert mismatch.returncode < 0 and '[ppu-liveness] mismatch at guest PC 0000E520: r8' in mismatch.stderr
                print('PASS may-dirty diagnostic: ' + mismatch.stderr.strip(), flush=True)
                for flag in ('cr0', 'xca'):
                    for polarity in ('0', '1'):
                        mismatch = subprocess.run([str(binary), flag, polarity], capture_output=True, text=True)
                        assert mismatch.returncode < 0 and f'mismatch at guest PC 0000E650: {flag}' in mismatch.stderr
                        print(f'PASS may-dirty polarity {polarity}: {mismatch.stderr.strip()}', flush=True)
                for n in range(20):
                    for half in range(2):
                        mismatch = subprocess.run([str(binary), '--verify-vector', str(n), str(half)],
                                                  capture_output=True, text=True)
                        assert mismatch.returncode < 0 and mismatch.stderr.splitlines() == [
                            f'[ppu-liveness] mismatch at guest PC 0000E720: v{n}',
                        ], mismatch
                print('PASS vector may-dirty diagnostic: both halves of v0 through v19', flush=True)
                mismatch = subprocess.run([str(binary), '--verify-reload'], capture_output=True, text=True)
                assert mismatch.returncode < 0 and mismatch.stderr.splitlines() == [
                    '[ppu-liveness] mismatch at guest PC 0000E800: r20',
                ], mismatch
                print('PASS post-drain nonvolatile diagnostic: ' + mismatch.stderr.strip(), flush=True)
        if not (args.sanitize or args.thinlto):
            test_program_lift(work, common)
    # The lifter's PPU_MM_SNAP stays the first line, ahead of the locals (#161).
    out = p.rewrite(p.MM_SNAP + SYNTHETIC, '00001000').splitlines()
    assert out[0] == p.MM_SNAP.rstrip('\n') and out.count(out[0]) == 1, out[:3]
    assert any(l.startswith('    uint64_t r3 = ctx->gpr[3]') for l in out[1:]), out[:4]
    assert 'ctx->gpr[4] +=' not in '\n'.join(out), 'registers not converted'
    unit = p.ROOT / 'port/recompiled/ppu_recomp_075.cpp'
    if unit.exists():
        _, report = p.generate_all(unit.read_text())
        total = report['converted'] + report['kept']
        assert report['converted'] > p.MIN_CONVERTED * total, report
        print(f"PASS unit 075 --all: {report['converted']}/{total} converted")
    else:
        print('SKIP: unit 075 --all conversion (no local lift)')
    # Fail closed when an input changes or an opaque context observer appears.
    try:
        p.rewrite('        observer(ctx);\n        return;\n', '00001000')
    except ValueError:
        pass
    else:
        raise AssertionError('Unknown observer accepted')
    source = (p.ROOT / 'port/recompiled/ppu_recomp_091.cpp').read_text()
    source = source.replace(p.body(source, '00D18624'), '        return;\n')
    try:
        p.generate(source, '091')
    except ValueError:
        pass
    else:
        raise AssertionError('Changed production input accepted')
    print('PASS input guards; no iPhone gameplay or thermal claim.')


if __name__ == '__main__':
    main()
