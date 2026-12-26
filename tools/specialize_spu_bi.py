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

from specialize_job_merge import EDGE, PURE, ROOT, functions, merged_body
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
                 'direct_edges': sum(int(e[1], 16) in members for members in groups
                                     for pc in members for e in EDGE.finditer(bodies[pc][3]))}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--generate', type=Path, required=True)
    args = parser.parse_args()
    source = (ROOT / 'port/spu' / MODULE / 'spu_recomp.c').read_text()
    if hashlib.sha256(old_form(source).encode()).hexdigest() != SHA256:
        raise SystemExit('e1540 source changed: re-audit bi fusion before building.')
    output, report = generate(source, (ROOT / 'port/spu/jobmods_register.c').read_text())
    args.generate.write_text(output)
    args.generate.with_suffix('.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f"SPU bi fusion {MODULE}: {report['bi_fused']}/{report['bi_sites']} bi, "
          f"{report['direct_edges']} direct edges, {report['merged_blocks']} blocks, "
          f"{len(report['groups'])} regions")


if __name__ == '__main__':
    main()
