#!/usr/bin/env python3
"""Fuse checked WWS basic blocks after the existing arithmetic specializations.

Only the two measured iOS modules are accepted. Original function symbols,
reference bodies and all specialized bodies remain available. Call/channel/
interrupt boundaries are not crossed; direct edges in bounded regions become
guarded gotos. Generated game code belongs in the SDK-specific build directory.
"""
import argparse
import hashlib
from spu_lift_compat import old_form  # hash guards audit the pre-upstream lift
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
HASHES = {
    'jobmod_e5d3c4d056fe_e12E10': 'd452a79bd378b08975af8094d7189bf52eba8fe73232aecd107a5e54f24a6bb6',
    'jobmod_be896a6374ba_e12230': '2e5ea1971e8dee9edb493a4f96182a719dffae588ffeff15a378aa1d3f9cf7f9',
}
FUNCTION = re.compile(r'^void (jobmod_\w+_spu_func_([0-9A-F]{8}))\(spu_context\* ctx\) \{\n(.*?)^\}', re.M | re.S)
# Tail branch: trampoline form, or upstream's SPU_DIRECT (same groups).
EDGE = re.compile(r'\{ (?:ctx->pc = 0x|SPU_DIRECT\(ctx, 0x)([0-9A-F]+)(?:; g_spu_trampoline_fn = |, )'
                  r'(jobmod_\w+_spu_func_([0-9A-F]{8}))(?:; return;|\);) \}')
DIRECT_CALL = re.compile(
    r'ctx->gpr\[0\] = spu_link\(0x[0-9A-F]+\); '
    r'\{ int32_t _si = \(int32_t\)ctx->image_id; '
    r'(?:uint32_t _dr = ctx->drain_ret_pc; ctx->drain_ret_pc = 0x[0-9A-F]+; )?ctx->host_depth\+\+; '
    r'jobmod_\w+_spu_func_[0-9A-F]+\(ctx\); spu_drain_call\(ctx, 0x[0-9A-F]+\); '
    r'ctx->host_depth--; (?:ctx->drain_ret_pc = _dr; )?spu_img_restore\(ctx, _si\); \}'
)
PROTECTED_PCS = {0x8120, 0x8380, 0x88D8}
# An allowlist is intentional: a new helper must be audited before fusion.
PURE = set('a ai and andbi andhi andi andc bg ceq ceqb ceqbi ceqh ceqhi ceqi cflts cfltu cgt cgtb cgtbi cgth cgthi cgti clgt clgtb clgtbi clgth clgthi clgti clz cntb csflt cuflt cbd cbx chd chx cwd cwx cdd cdx eqv fa fceq fcgt fcmgt fcmeq fi fm fma fms fnms frest frsqest fs fsmb fsmbi fsmh fsm gb gbb gbh il ilh ilhu ila iohl ls_read128 ls_write128 mpy mpyh mpyhh mpyhhu mpyi mpyu mpyui nand nor or orbi orhi ori orc orx rot roti roth rothi rothm rothmi rotm rotmi rotma rotmai rotmah rotmahi rotqbi rotqbii rotqby rotqbyi rotqbybi rotqmbi rotqmbii rotqmby rotqmbyi rotqmbybi selb sf sfi shl shli shlh shlhi shlqbi shlqbii shlqby shlqbyi shlqbybi shufb sumb xsbh xshw xswd xor xorbi xorhi xori'.split())


def functions(source):
    return {int(m[2], 16): m for m in FUNCTION.finditer(source)}


def regions(source, original, max_lines=800, allow_calls=False):
    current, baseline = functions(source), functions(original)
    eligible = {}
    for pc, m in current.items():
        # Preserve every previously validated specialization byte-for-byte.
        if pc not in baseline or m[0] != baseline[pc][0]:
            continue
        if allow_calls and pc in PROTECTED_PCS:
            continue
        body = m[3]
        stripped = EDGE.sub('', body)
        if allow_calls:
            stripped = DIRECT_CALL.sub('', stripped)
        helpers = set(re.findall(r'\bspu_(\w+)\(', stripped))
        if helpers - PURE:
            continue
        if 'goto ' in stripped or 'loc_' in stripped:
            if not allow_calls:
                continue
            defined = set(re.findall(r'\b(loc_[0-9A-Za-z_]+):', stripped))
            used = set(re.findall(r'\bgoto\s+(loc_[0-9A-Za-z_]+)\s*;', stripped))
            if not used <= defined:
                continue
        if re.search(r'\bjobmod_\w+\(', stripped) or re.search(r'ctx->(?!gpr\[|pc\b)', stripped):
            continue
        if any(int(e[1], 16) != int(e[3], 16) for e in EDGE.finditer(body)):
            raise ValueError('Direct branch PC and function disagree')
        eligible[pc] = m
    adjacent = {pc: set() for pc in eligible}
    for pc, m in eligible.items():
        for edge in EDGE.finditer(m[3]):
            target = int(edge[1], 16)
            if target in eligible:
                adjacent[pc].add(target)
                adjacent[target].add(pc)
    remaining = set(eligible)
    groups = []
    while remaining:
        todo, chosen, size = [min(remaining)], [], 0
        while todo:
            pc = todo.pop()
            if pc not in remaining:
                continue
            cost = len(eligible[pc][3].splitlines())
            if chosen and size + cost > max_lines:
                continue
            remaining.remove(pc)
            chosen.append(pc)
            size += cost
            todo.extend(sorted(adjacent[pc] & remaining, reverse=True))
        if len(chosen) > 1:
            groups.append(sorted(chosen))
    return current, groups


def merged_body(module, members, bodies, name, allow_calls=False):
    out = [f'static __attribute__((noinline)) void {name}(spu_context* ctx, uint32_t entry) {{',
           '    switch (entry) {']
    for pc in members:
        out.append(f'    case 0x{pc:X}: goto merged_{pc:X};')
    out += ['    default: abort();', '    }']
    for pc in members:
        def fuse(m):
            target = int(m[1], 16)
            if target not in members:
                # SPU_DIRECT's musttail needs the caller's signature; this one adds `entry`.
                return f'{{ ctx->pc = 0x{m[1]}; g_spu_trampoline_fn = {m[2]}; return; }}'
            return ('{ ctx->pc = 0x' + m[1] + '; '
                    f'if (ms_job_merge_hop(ctx)) goto merged_{target:X}; '
                    f'g_spu_trampoline_fn = {m[2]}; return; }}')
        # Braces isolate any local declarations in the original block.
        block_body = re.sub(r'\bloc_([0-9A-Za-z_]+)\b', lambda lm: f'merged_loc_{pc:X}_{lm[1]}', bodies[pc][3])
        prefix = ''
        if allow_calls and module == 'jobmod_e5d3c4d056fe_e12E10' and pc == 0xA87C and 0xABEC in members:
            prefix = (
                '#if defined(__aarch64__)\n'
                '        { uint32_t _sk = ms_e12e10_a87c_fast_skip(ctx, ctx->gpr[80], ctx->gpr[81], ctx->gpr[82], '
                'ctx->gpr[83], ctx->gpr[84], ctx->gpr[85], ctx->gpr[86], ctx->gpr[87], ctx->gpr[88], '
                'ctx->gpr[89], ctx->gpr[90], ctx->gpr[91], ctx->gpr[93], ctx->gpr[94], ctx->gpr[95], '
                'ctx->gpr[96], ctx->gpr[97], ctx->gpr[98], ctx->gpr[101]);\n'
                '        if (_sk) { ctx->gpr[85] = ms_obb_add_u32(ctx->gpr[85], _sk); '
                'ctx->gpr[80] = ms_obb_add_u32(ctx->gpr[80], (uint32_t)(0u - _sk * 128u)); '
                'if (ctx->gpr[85]._u32[0] == ctx->gpr[86]._u32[0]) goto merged_ABEC; } }\n'
                '#endif\n'
            )
        out += [f'merged_{pc:X}: {{', prefix + EDGE.sub(fuse, block_body), '    return;', '}']
    out.append('}')
    return '\n'.join(out)


def inline_pure_leaf(source, module):
    """Inline jobmod_be896a6374ba_e12230_spu_func_000058D0 (pure 17-line leaf,
    zero branches/calls/DMA) into its hot call site in 000051B8, eliminating
    the per-edge host_depth/spu_drain_call/spu_img_restore bracket."""
    if module != 'jobmod_be896a6374ba_e12230':
        return source
    call = re.search(
        r'\{ int32_t _si = \(int32_t\)ctx->image_id; '
        r'(?:uint32_t _dr = ctx->drain_ret_pc; ctx->drain_ret_pc = 0x52C0; )?ctx->host_depth\+\+; '
        r'jobmod_be896a6374ba_e12230_spu_func_000058D0\(ctx\); '
        r'spu_drain_call\(ctx, 0x52C0\); ctx->host_depth--; (?:ctx->drain_ret_pc = _dr; )?'
        r'spu_img_restore\(ctx, _si\); \}', source)
    if not call:
        return source
    call_pat = call[0]
    leaf_m = next((m for m in FUNCTION.finditer(source) if int(m[2], 16) == 0x58D0), None)
    if not leaf_m:
        return source
    leaf_body = leaf_m[3]
    if 'SPU_RET(ctx);' not in leaf_body or 'spu_wrch' in leaf_body or 'spu_rdch' in leaf_body or 'if (' in leaf_body:
        return source
    inlined = '{\n' + leaf_body.replace('SPU_RET(ctx);', 'ctx->pc = ctx->gpr[0]._u32[0];') + '        }'
    return source.replace(call_pat, inlined, 1)


def generate(source, original, module, allow_calls=False, inline_leaf=False):
    if inline_leaf:
        source = inline_pure_leaf(source, module)
    bodies, groups = regions(source, original, allow_calls=allow_calls)
    additions, replacements = [], {}
    for members in groups:
        name = f'ms_merged_{module}_{members[0]:X}'
        additions.append(merged_body(module, members, bodies, name, allow_calls=allow_calls))
        for pc in members:
            m = bodies[pc]
            replacements[pc] = (f'void {m[1]}(spu_context* ctx) {{\n'
                f'    if (ms_job_merge_enabled() && ctx->policy_mode) {{ {name}(ctx, 0x{pc:X}); return; }}\n'
                + m[3] + '}')
    rewritten = FUNCTION.sub(lambda m: replacements.get(int(m[2], 16), m[0]), source)
    # Insert after includes but before the first function, so the original
    # generated header has declared every fallback target.
    at = rewritten.index('void ' + next(iter(bodies.values()))[1] + '(')
    rewritten = rewritten[:at] + '\n'.join(additions) + '\n\n' + rewritten[at:]
    report = {'module': module, 'groups': groups,
              'merged_blocks': sum(map(len, groups)),
              'internal_edges': sum(int(e[1], 16) in members for members in groups
                                    for pc in members for e in EDGE.finditer(bodies[pc][3])),
              'source_sha256': hashlib.sha256(source.encode()).hexdigest()}
    header = '#include "spu_job_merge.h"\n'
    if allow_calls and module == 'jobmod_e5d3c4d056fe_e12E10':
        header += '#include "spu_particle_obb.h"\n'
    return header + rewritten, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--module', choices=HASHES, required=True)
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--generate', type=Path, required=True)
    parser.add_argument('--allow-calls', action='store_true')
    parser.add_argument('--inline-leaf', action='store_true')
    args = parser.parse_args()
    original = (ROOT / 'port/spu' / args.module / 'spu_recomp.c').read_text()
    if hashlib.sha256(old_form(original).encode()).hexdigest() != HASHES[args.module]:
        raise SystemExit('WWS source changed: re-audit block fusion before building.')
    source, report = generate(args.input.read_text(), original, args.module,
                              allow_calls=args.allow_calls, inline_leaf=args.inline_leaf)
    if not report['internal_edges']:
        raise SystemExit('No mergeable edges; refusing an ineffective candidate.')
    args.generate.write_text(source)
    args.generate.with_suffix('.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f"WWS merge {args.module}: {len(report['groups'])} regions, "
          f"{report['merged_blocks']} blocks, {report['internal_edges']} internal edges")


if __name__ == '__main__':
    main()
