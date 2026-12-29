#!/usr/bin/env python3
"""Fuse constant-target `bi` edges in the audited e1540 WWS module (#51).

A `bid`/`bie` through a register proved to hold an `ila` constant becomes a
guarded goto when its target is in the same region. The interrupt-enable write
stays, and ms_bi_hop() (port/spu_bi_fusion.h) falls back to
spu_indirect_branch whenever the resolver could do more than select the same
module. Generated game code belongs in the build directory.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re

from specialize_job_merge import EDGE, PURE, functions, merged_body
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


def overlay_identity(registry):
    """Image id and 16-byte header the resolver uses to recognise the module."""
    found = re.findall(r'sig\[16\] = \{([^}]*)\};\s*spu_begin_image\((\d+)\); '
                       + MODULE + r'_spu_recomp_register\(\);', registry)
    if len(found) != 1:
        raise ValueError(f'{MODULE}: expected one overlay registration, found {len(found)}')
    header = bytes(int(b, 0) for b in found[0][0].split(','))
    if len(header) != 16:
        raise ValueError(f'{MODULE}: overlay signature is not 16 bytes')
    return int(found[0][1]), header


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

    image, header = overlay_identity(registry)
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
    lo, hi = (int.from_bytes(header[i:i + 8], 'little') for i in (0, 8))
    prefix = (f'#define MS_BI_IMAGE {image}\n#define MS_BI_HEADER_LO 0x{lo:016X}ull\n'
              f'#define MS_BI_HEADER_HI 0x{hi:016X}ull\n#include "spu_bi_fusion.h"\n')
    out = out[:at] + prefix + '\n'.join(regions) + '\n\n' + out[at:]
    return out, {'module': MODULE, 'groups': groups, 'merged_blocks': sum(map(len, groups)),
                 'bi_sites': len(BI.findall(source)), 'bi_fused': len(targets),
                 'direct_edges': direct_edges}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', type=Path, required=True, help='e1540 spu_recomp.c')
    parser.add_argument('--registry', type=Path, required=True, help='jobmods_register.c')
    parser.add_argument('--generate', type=Path, required=True)
    args = parser.parse_args()
    source = args.input.read_text()
    if hashlib.sha256(old_form(source).encode()).hexdigest() != SHA256:
        raise SystemExit('e1540 source changed: re-audit bi fusion before building.')
    output, report = generate(source, args.registry.read_text())
    args.generate.write_text(output)
    args.generate.with_suffix('.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f"SPU bi fusion {MODULE}: {report['bi_fused']}/{report['bi_sites']} bi, "
          f"{report['direct_edges']} direct edges, {report['merged_blocks']} blocks, "
          f"{len(report['groups'])} regions")


if __name__ == '__main__':
    main()
