#!/usr/bin/env python3
"""Fuse constant-target `bi` edges in the audited streamed WWS modules (#51).

A `bid`/`bie` through a register proved to hold an `ila` constant becomes a
guarded transfer to its target. The interrupt-enable write stays, and
ms_bi_hop() (port/spu_bi_fusion.h) falls back to spu_indirect_branch whenever
the resolver could do more than select the same module.

e1540 is fused first in its chain: its blocks move into regions and the hop is
a goto. e1CD90 and e12230 are fused last, on the output of their other passes:
only the `bi` statement changes and the hop is a tail call, so everything those
passes installed stays as it is. Generated game code belongs in the build
directory.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re

from specialize_job_merge import EDGE, PURE, functions, merged_body
from specialize_native_geometry import functions as definitions
from spu_lift_compat import old_form

MODULE = 'jobmod_aeb1309d94e0_e1540'
SHA256 = '975fb7a5e2f1ef91b9387bfc2707716b111429d3897d2b281079e7683c1515a0'
BI = re.compile(r'ctx->int_enable = ([01]); ctx->pc = ctx->gpr\[(\d+)\]\._u32\[0\]; '
                r'g_spu_trampoline_fn = spu_indirect_branch; return;')
ILA = re.compile(r'ctx->gpr\[(\d+)\] = spu_ila\(0x([0-9A-F]+)\);')
STORE = re.compile(r'\s*(?:spu_ls_write128|spu_wrch)\(ctx, [^;]*\);|\s*/\* nop \*/;')
ASSIGN = re.compile(r'\s*ctx->gpr\[(\d+)\] = [^;=]*;')
LINK = re.compile(r'spu_link\(0x([0-9A-F]+)\)')
# PCs the resolver gives a policy, syscall or restart meaning.
RESERVED = {0x0, 0x9C0, 0x9D0, 0xA00, 0xA70, 0x3FF00}
CHANNELS = {'wrch', 'rdch'}
# Audited coverage. The hash ignores the lifter's mechanical changes (old_form),
# and those can still alter which edges fuse. Update only after a re-audit.
AUDITED_EDGES = {tuple(int(pc, 16) for pc in edge.split('>')) for edge in '''
    41D0>41E8 4210>4218 4218>4220 4330>4360 4360>4390 4390>4398 4398>43B0 4488>4528 4528>4548
    4578>4580 4580>4598 4654>4660 4660>4678 4ED8>4EF8 4EF8>4F20 4F20>4F50 4F50>4F78 4F80>4F88
    4FA4>4FB0 4FB8>4FC8 4FC8>4FF0 5000>5008 5008>5030 5030>5048 5048>5070 5070>5080 5080>50A8
    50A8>50B8 50B8>50E0 50F8>5108 5108>5138 513C>5148 5148>5178 5180>51A0 51A0>51C8 51C8>51F8
    51F8>5228 5230>5238 524C>5268 5270>5278 5278>52A8 52B8>52C8 52C8>52F8 52F8>5310 5310>5340
    5340>5350 5350>5380 5380>5390 5390>53C0
'''.split()}
AUDITED_REGIONS = [[int(pc, 16) for pc in region.split()] for region in (
    '4118 41D0 41E8 4210 4218 4220 4308',
    '4290 4330 4360 4390 4398 43B0',
    '4418 4434 4448 4488 4528 4548 4570 4578 4580 4598 4630 464C 4650 4654 4660 4678 4690 46C0 '
    '4740 4758 4780 4798 47C0 47D8 4800 4818 4840 4858 4880 4898 48C0 48F8 4B98 4BE0 4D28 4DA0 '
    '4DC8 4ED8 4EF8 4F20 4F50 4F78 4F80 4F88 4FA4 4FB0 4FB8 4FC8 4FF0 5000 5008 5030 5048 5070 '
    '5080 50A8 50B8 50E0 50F8 5108 5138 513C 5148 5178 5180 51A0 51C8 51F8 5228 5230 5238 524C '
    '5268 5270 5278 52A8 52B8 52C8 52F8 5310 5340 5350 5380 5390 53C0 53D8 53E0 53E8 53F0 53F8 '
    '5400 5408 5410',
)]
AUDITED_DIRECT_EDGES = 92
# Modules fused last: lift hash and the edges between blocks without guest calls.
LAST = {
    'jobmod_cf284ea1fded_e1CD90': ('6c30791a7bf4277732eeebfa6b366af1e0f8ad44c4aa232fb008bc7ffcbd268d', '''
        20890>208A8 208D0>208D8 208D8>208E0 209F0>20A20 20A20>20A50 20A50>20A58 20A58>20A70
        20D40>20D68'''),
    'jobmod_be896a6374ba_e12230': ('2e5ea1971e8dee9edb493a4f96182a719dffae588ffeff15a378aa1d3f9cf7f9', '''
        41C8>41E0 4208>4210 4210>4218 4328>4358 4358>4390 4390>4398 4398>43B0 4C80>4DB0 4DB0>4DE0
        4DE0>4DE8 4DE8>4E08 4F28>4F80 4F80>4FB8 4FB8>4FE0 4FE0>5008 5008>5030 5030>5058 5058>5088
        5088>50B0 50B0>50B8 50B8>50D0 6B40>6B90 6B90>6BB8 8770>87D0 87D0>8810 8810>8818 8818>8840
        8840>8848 8848>8878 8878>8884 8884>88B0 88B0>88B8 88B8>88D8 8F08>8F28 8F28>8F58 9908>9958
        9958>9980 9EC0>9EE0 9EE0>9F08 9F08>9F20 9F20>9F48 9F48>9F50 9F50>9F70 ADB8>ADD8 ADD8>AE00
        AE44>AE68 AE68>AEA0 D980>DAD0 DAD0>DB00 10228>10298 10298>102B8'''),
}


def bi_target(body):
    """Constant target of a block's final bi, or None when it is not proved."""
    known = {}
    for line in body.splitlines():
        site = BI.search(line)
        if site:
            return known.get(int(site[2]))
        ila, assign = ILA.fullmatch(line.strip()), ASSIGN.fullmatch(line)
        if ila:
            known[int(ila[1])] = int(ila[2], 16)
        elif assign:
            known.pop(int(assign[1]), None)
        elif not STORE.fullmatch(line):
            known.clear()  # label, branch, call or an unknown statement
    return None


def overlay_identity(registry, module=MODULE):
    """Image id and 16-byte header the resolver uses to recognise the module."""
    found = re.findall(r'sig\[16\] = \{([^}]*)\};\s*spu_begin_image\((\d+)\); '
                       + module + r'_spu_recomp_register\(\);', registry)
    if len(found) != 1:
        raise ValueError(f'{module}: expected one overlay registration, found {len(found)}')
    header = bytes(int(b, 0) for b in found[0][0].split(','))
    if len(header) != 16:
        raise ValueError(f'{module}: overlay signature is not 16 bytes')
    return int(found[0][1]), header


def identity_prefix(registry, module=MODULE):
    image, header = overlay_identity(registry, module)
    lo, hi = (int.from_bytes(header[i:i + 8], 'little') for i in (0, 8))
    return (f'#define MS_BI_IMAGE {image}\n#define MS_BI_HEADER_LO 0x{lo:016X}ull\n'
            f'#define MS_BI_HEADER_HI 0x{hi:016X}ull\n#include "spu_bi_fusion.h"\n')


def check_lift(source, module, digest):
    if hashlib.sha256(old_form(source).encode()).hexdigest() != digest:
        raise ValueError(f"{module.split('_')[-1]} source changed: re-audit bi fusion before building.")


def generate_last(source, registry, module, original):
    """Fuse `source`, the output of the module's other passes. Edges are proved on the lift."""
    digest, audited = LAST[module]
    check_lift(original, module, digest)
    audited = {tuple(int(pc, 16) for pc in edge.split('>')) for edge in audited.split()}
    lift, blocks = functions(original), definitions(source)
    calls = {int(pc, 16) for pc in LINK.findall(original)}
    # A nested call changes drain_ret_pc, which only the drain loop sets again.
    plain = {pc for pc, m in lift.items() if 'spu_drain_call(' not in m[3]}
    edges = {(pc, bi_target(lift[pc][3])) for pc in plain}
    edges = {(pc, t) for pc, t in edges if t in plain and t not in RESERVED | calls}
    if edges != audited:
        raise ValueError(f'{module}: fused coverage changed, re-audit bi fusion before building: '
                         f"{sorted(f'{pc:X}>{t:X}' for pc, t in edges ^ audited)}")
    out = source
    for pc, t in sorted(edges):
        text, _, _, body = blocks[pc]
        # An earlier pass may own a target, but must not have added a guest call to it.
        if body != lift[pc][3] or 'spu_drain_call(' in blocks[t][3] or source.count(text) != 1:
            raise ValueError(f'{module}: an earlier pass changed {pc:X} or {t:X}, re-audit bi fusion')
        fused, count = BI.subn(lambda s: f'ctx->int_enable = {s[1]}; ctx->pc = 0x{t:X}; '
                               f'if (ms_bi_hop(ctx)) SPU_TAILCALL({blocks[t][1]}(ctx)); '
                               'g_spu_trampoline_fn = spu_indirect_branch; return;', text)
        if count != 1:
            raise ValueError(f'{module}: expected one bi in {pc:X}, found {count}')
        out = out.replace(text, fused, 1)
    at = min(out.index(f'void {m[1]}(spu_context* ctx) {{') for m in blocks.values())
    return out[:at] + identity_prefix(registry, module) + out[at:], {
        'module': module, 'bi_sites': len(BI.findall(original)), 'bi_fused': len(edges),
        'edges': [f'{pc:X}>{t:X}' for pc, t in sorted(edges)]}


def generate(source, registry):
    bodies = functions(source)
    calls = {int(pc, 16) for pc in LINK.findall(source)}
    eligible, targets = {}, {}
    for pc, m in bodies.items():
        body = m[3]
        rest = EDGE.sub('', BI.sub('', body))
        if ({*re.findall(r'\bspu_(\w+)\(', rest)} - PURE - CHANNELS
                or re.search(r'\bjobmod_\w+\(|\bloc_|\bgoto\b|ctx->(?!gpr\[|pc\b)', rest)):
            continue
        eligible[pc] = m
        target = bi_target(body)
        if target in bodies and target not in RESERVED | calls:
            targets[pc] = target
    targets = {pc: t for pc, t in targets.items() if pc in eligible and t in eligible}

    # Regions are connected through bi and direct edges between eligible blocks.
    near = {pc: set() for pc in eligible}
    for pc, m in eligible.items():
        for t in [int(e[1], 16) for e in EDGE.finditer(m[3])] + [targets.get(pc)]:
            if t in eligible:
                near[pc].add(t)
                near[t].add(pc)
    left, groups = set(eligible), []
    while left:
        todo, members = [min(left)], set()
        while todo:
            pc = todo.pop()
            if pc not in members:
                members.add(pc)
                todo.extend(near[pc] - members)
        left -= members
        if members & targets.keys():
            groups.append(sorted(members))
    direct_edges = sum(int(e[1], 16) in members for members in groups
                       for pc in members for e in EDGE.finditer(bodies[pc][3]))
    drift = {f'{pc:X}>{t:X}' for pc, t in targets.items() ^ AUDITED_EDGES}
    if drift or groups != AUDITED_REGIONS or direct_edges != AUDITED_DIRECT_EDGES:
        raise ValueError(f'{MODULE}: fused coverage changed, re-audit bi fusion before building: '
                         f'bi edges {sorted(drift)}, regions {list(map(len, groups))}, '
                         f'{direct_edges} direct edges')

    def fuse(pc):
        if pc not in targets:
            return eligible[pc][3]
        t = targets[pc]
        return BI.sub(lambda s: f'ctx->int_enable = {s[1]}; ctx->pc = 0x{t:X}; '
                      f'if (ms_bi_hop(ctx)) goto merged_{t:X}; '
                      'g_spu_trampoline_fn = spu_indirect_branch; return;', eligible[pc][3])

    regions, entries = [], {}
    for members in groups:
        name = f'ms_bi_{MODULE}_{members[0]:X}'
        regions.append(merged_body(MODULE, members, {pc: {3: fuse(pc)} for pc in members}, name))
        for pc in members:
            # The guards reject every hop outside policy mode, so one body serves both.
            entries[bodies[pc][0]] = (f'void {bodies[pc][1]}(spu_context* ctx) {{\n'
                                      f'    {name}(ctx, 0x{pc:X});\n}}')
    out = source
    for old, new in entries.items():
        out = out.replace(old, new, 1)
    at = out.index('void ' + next(iter(bodies.values()))[1] + '(')
    out = out[:at] + identity_prefix(registry) + '\n'.join(regions) + '\n\n' + out[at:]
    return out, {'module': MODULE, 'groups': groups, 'merged_blocks': sum(map(len, groups)),
                 'bi_sites': len(BI.findall(source)), 'bi_fused': len(targets),
                 'direct_edges': direct_edges}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--module', choices=[MODULE, *LAST], default=MODULE)
    parser.add_argument('--input', type=Path, required=True, help='e1540 lift, or the last pass output of the others')
    parser.add_argument('--original', type=Path, help='unmodified lift; required except for e1540')
    parser.add_argument('--registry', type=Path, required=True, help='jobmods_register.c')
    parser.add_argument('--generate', type=Path, required=True)
    args = parser.parse_args()
    if (args.module == MODULE) != (args.original is None):
        parser.error('--original belongs to the modules fused last')
    source, registry = args.input.read_text(), args.registry.read_text()
    try:
        if args.module == MODULE:
            check_lift(source, MODULE, SHA256)
            output, report = generate(source, registry)
        else:
            output, report = generate_last(source, registry, args.module, args.original.read_text())
    except ValueError as error:
        raise SystemExit(str(error))
    args.generate.write_text(output)
    args.generate.with_suffix('.json').write_text(json.dumps(report, indent=2) + '\n')
    regions = (f", {report['direct_edges']} direct edges, {report['merged_blocks']} blocks, "
               f"{len(report['groups'])} regions") if args.module == MODULE else ''
    print(f"SPU bi fusion {args.module}: {report['bi_fused']}/{report['bi_sites']} bi{regions}")


if __name__ == '__main__':
    main()
