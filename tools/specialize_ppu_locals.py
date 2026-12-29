#!/usr/bin/env python3
"""PPU register locals with conservative or whole-program writeback.

The iOS pilot retains originals behind MOTORSTORM_PPU_LOCALS=0. macOS ALL can
opt in to liveness and nonvolatile reload suppression across proved lifted
edges. Never edits a lifted input.
"""
import argparse
from collections import Counter, defaultdict, deque
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import tempfile

ROOT = Path(__file__).resolve().parents[1]
UPSTREAM = ROOT / 'tools/third_party/ps3recomp/ppu_nv_dirty.py'
spec = importlib.util.spec_from_file_location('motorstorm_nv_dirty', UPSTREAM)
nv = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nv)

# Historical main/physics CPU samples. Validate each body independently so
# unrelated regeneration in these large units does not invalidate the pilot.
# 2026-12-22: re-audited vs build/macos-stable; only PPU_MM_SNAP and ppu_vperm changed.
FUNCTIONS = {
    '075': {'00A2ECAC': 'be77e7a8c6bdcc9906a74c24e293459e1f1efeb9ace0c6a3dd94822553aac4e7',
            '00A3AD78': '2a9467946c48e829c7ab5024866670810fc6dce60f0d327ef44687fc56f74072'},
    '091': {'00D18624': '1bcb7ad7d46e78909020dedd8b793c40d8a734dc483adb7a041a4be323269414'},
    '092': {'00D4CCC4': '83cdce3daa40a8e3218ab41756ed9b589a1aba3d94bcc8a3fb99f6002e635067'},
}
FUNCTION = re.compile(r'^void func_([0-9A-F]{8})\(ppu_context\* ctx\) \{\n(.*?)^\}', re.M | re.S)
PURE_HELPERS = {
    'if', 'for', 'switch', 'void', 'memcpy', 'sqrt', 'VM_RAW_ST',
    'ppc_rldic', 'ppc_rldicl', 'ppc_rldicr', 'ppc_rldimi', 'ppc_rlw64', 'ppc_srad',
    'ppu_fadd', 'ppu_fdiv', 'ppu_fmadd_core', 'ppu_fmul', 'ppu_fp_single',
    'ppu_frsp', 'ppu_fsub', 'ppu_timebase_now',
    'vm_raw_ld16', 'vm_raw_st16', 'vm_read8', 'vm_read16', 'vm_read32', 'vm_read64',
    'vm_write8', 'vm_write32', 'vm_write64',
    'vmx_vaddfp', 'vmx_vcmpgtfp', 'vmx_vcmpeqfp', 'vmx_vmaddfp',
    'vmx_vnmsubfp', 'vmx_vrsqrtefp', 'vmx_vsubfp',
    # Reviewed for --all: values, register-slot pointers or guest memory only.
    'ppc_sraw', 'ppc_mulhd', 'ppc_mulhdu', 'ppu_f2i32', 'ppu_f2i64', 'fabs',
    '__builtin_clz', '__builtin_clzll', 'memset', 'PPU_FENCE', 'VM_RAW_LD',
    'vm_write16', 'ppu_vstu4', 'vmx_vrefp', 'vmx_vminfp', 'vmx_vmaxfp',
    'vmx_vsumsws', 'vmx_vcfsx', 'vmx_vctsxs', 'vmx_vcmpequw', 'vmx_vcmpgefp',
    'vmx_vcmpgtuh', 'vmx_vcmpgtuw',
    # ppu_vperm (lifter helper): writes its first vr slot, reads the other three.
    'ppu_vperm',
    'vm_stack_read8', 'vm_stack_read16', 'vm_stack_read32', 'vm_stack_read64',
    'vm_stack_write8', 'vm_stack_write16', 'vm_stack_write32', 'vm_stack_write64',
}
# --all: r1-relative guest accesses use the raw thread-private stack helpers.
STACK_ACCESS = re.compile(r'\bvm_(read|write)(8|16|32|64)\((ctx->gpr\[1\])(?=[ ,)])')
# TOC-relative (r2) reads load the ELF data segment the GPU never writes.
TOC_READ = re.compile(r'\bvm_read(8|16|32|64)\((ctx->gpr\[2\] \+ -?0x[0-9A-F]+\))')
MIN_CONVERTED = 0.95  # every unit converts >= 97% (2026-12-22)
TRANSFERS = {'DRAIN_TRAMPOLINE', 'ps3_indirect_call', 'ps3_hle_call', 'lv2_syscall'}
FUNCTION_REF = re.compile(r'\bfunc_([0-9A-Fa-f]{8})\b')
DEFINITION = re.compile(r'\bfunc_([0-9A-Fa-f]{8})\s*\([^;{}]*\)\s*\{')
TABLE_ROW = re.compile(r'\{ 0x([0-9A-F]{8})ULL, func_\1, "func_\1" \},')
TAIL_SLOT = re.compile(r'\bg_trampoline_fn\b')
PROVED_TAIL = re.compile(r'\bg_trampoline_fn = \(void\(\*\)\(void\*\)\)func_[0-9A-F]{8};')
NATIVE_COPY = '00D18624'
FIFO_PACK = {'00D2F680', '00D2F838'}
NV_RELOAD_DENY = {int(NATIVE_COPY, 16)}
WRITEBACK_MASKS = {
    'GPR': sum(bit for key, bit in nv.CBIT.items() if key[0] == 'g'),
    'FPR': sum(bit for key, bit in nv.CBIT.items() if key[0] == 'f'),
    'CTR': nv.CTR,
    'CR': nv.CRF,
    'XER': nv.XCA,
    'VR': sum(bit for key, bit in nv.CBIT.items() if key[0] == 'v'),
}


def body(source, address):
    found = [m for m in FUNCTION.finditer(source) if m[1] == address]
    if len(found) != 1:
        raise ValueError(f'Expected exactly one func_{address}')
    return found[0][2]


MM_SNAP = '    PPU_MM_SNAP\n'


def rewrite(original, address, stats=None):
    return rewrite_body(original, address, stats)[0]


def rewrite_body(original, address, stats, *, live=False, verify=False):
    # The lifter opens each body with PPU_MM_SNAP (declares _mm, no semicolon);
    # the upstream parser rejects it, so keep it ahead of the locals instead.
    snap = original.startswith(MM_SNAP)
    if snap:
        original = original[len(MM_SNAP):]
    # The upstream parser knows the lifter's statement grammar, not arbitrary
    # C++. Do not let a new context observer, escaped alias or helper slip by.
    masked = '\n'.join(nv._mask(line) for line in original.splitlines())
    names = set(re.findall(r'\b([A-Za-z_]\w*)\s*\(', masked))
    transfers = TRANSFERS | {'ps3_indirect_call_to'} if live else TRANSFERS
    unknown = {n for n in names if n not in PURE_HELPERS | transfers
               and not re.fullmatch(r'func_[0-9A-F]{8}', n)}
    if unknown:
        raise ValueError(f'Unreviewed helpers in {address}: {sorted(unknown)}')
    if live:
        # Only the read in the audited FP record template is a local-pure use.
        masked = masked.replace(nv.F_FREC[0], nv.F_FREC[0].replace('ctx->fpscr', '0u'))
    residual = re.sub(r'ctx->(?:gpr|fpr|vr)\[\d+\]|ctx->(?:cr|xer|ctr|lr|vscr)\b', '', masked)
    residual = re.sub(r'\b(?:func_[0-9A-F]{8}|DRAIN_TRAMPOLINE|ps3_indirect_call|lv2_syscall)\(ctx\)', '', residual)
    residual = re.sub(r'ps3_hle_call\(0x[0-9A-Fa-f]+u?, ctx\)', '', residual)
    if live:
        residual = re.sub(r'ps3_indirect_call_to\(ctx, (?:_t|0x[0-9A-Fa-f]+u?)\)', '', residual)
    if re.search(r'\bctx\b', residual):
        raise ValueError(f'Unreviewed context use in {address}')
    local_names = r'\b(?:r\d+|f\d+|v\d+|cr|xer|ctr' + (r'|cr[0-7]|xca' if live else '') + r')\b'
    if re.search(local_names, residual):
        raise ValueError(f'Local name collision in {address}')
    # Register selection and the full reload set are shared by all modes.
    sets = [set(map(int, re.findall(r'ctx->' + kind + r'\[(\d+)\]', masked)))
            for kind in ('gpr', 'fpr', 'vr')]
    sprs = set(re.findall(r'ctx->(cr|xer|ctr)\b', masked))
    regs = nv.Regs(*sets, sprs)
    reload = regs.reload_all()
    result, summary = nv.rewrite(original.splitlines(), int(address, 16), *sets, sprs,
                                 '    ' + regs.decl(), reload, stats=stats, live=live,
                                 verify=verify, strict=live, split=live)
    if result is None:
        reason = next(iter(stats.get('why', {})), 'parser rejected body') if stats else 'parser rejected body'
        raise ValueError(f'Unsupported control flow in {address}: {reason}')
    return (MM_SNAP if snap else '') + '\n'.join(result) + '\n', summary


def lower_stack(original):
    original = STACK_ACCESS.sub(r'vm_stack_\1\2(\3', original)
    return TOC_READ.sub(r'vm_stack_read\1(\2', original)


def generate(source, unit):
    selected = FUNCTIONS[unit]
    seen, report = set(), {}
    def replace(m):
        address, original = m[1], m[2]
        if address not in selected:
            return m[0]
        if hashlib.sha256(original.encode()).hexdigest() != selected[address]:
            raise ValueError(f'func_{address} changed; review and test before updating its hash')
        if address in seen:
            raise ValueError(f'Duplicate func_{address}')
        seen.add(address)
        stats = {}
        optimized = rewrite(original, address, stats)
        report[address] = stats
        return (f'static __attribute__((noinline)) void ms_original_{address}(ppu_context* ctx) {{\n'
                + original + '}\n\n'
                + f'static __attribute__((noinline)) void ms_locals_{address}(ppu_context* ctx) {{\n'
                + optimized + '}\n\n'
                + f'void func_{address}(ppu_context* ctx) {{\n'
                + f'    if (ms_ppu_locals_enabled()) ms_locals_{address}(ctx);\n'
                + f'    else ms_original_{address}(ctx);\n}}')
    output = FUNCTION.sub(replace, source)
    if seen != set(selected):
        raise ValueError(f'Missing functions: {set(selected) - seen}')
    return '#include "ppu_locals.h"\n' + output, report


def generate_all(source, keep_fifo_pack=False):
    """macOS: convert every function the pass accepts; others stay as lifted.
    No runtime fallback copy, so code size stays that of the lift."""
    report = {'converted': 0, 'kept': 0, 'reasons': {}}
    def replace(m):
        address, original = m[1], m[2]
        if keep_fifo_pack and address in FIFO_PACK:
            report['kept'] += 1
            return m[0]
        original = lower_stack(original)
        try:
            optimized = rewrite(original, address, {})
        except ValueError as error:
            report['kept'] += 1
            reason = str(error).split(' in ')[0].split(':')[0]
            report['reasons'][reason] = report['reasons'].get(reason, 0) + 1
            return f'void func_{address}(ppu_context* ctx) {{\n' + original + '}'
        report['converted'] += 1
        return f'void func_{address}(ppu_context* ctx) {{\n' + optimized + '}'
    return '#include "ppu_locals.h"\n' + FUNCTION.sub(replace, source), report


def registry(source):
    match = re.search(
        r'\bfunction_table\[\] = \{\n(.*?)^\};\nconst uint64_t function_table_count = (\d+);',
        source, re.M | re.S)
    if not match:
        raise ValueError('Unrecognized function table')
    table, count = match.groups()
    rows = table.strip().splitlines()
    if not rows or rows.pop().strip() != '{ 0, NULL, NULL }':
        raise ValueError('Missing function table sentinel')
    entries = set()
    for row in rows:
        match = TABLE_ROW.fullmatch(row.strip())
        if not match or int(match[1], 16) in entries:
            raise ValueError(f'Unrecognized or duplicate registry row: {row.strip()}')
        entries.add(int(match[1], 16))
    if not entries or len(entries) != int(count):
        raise ValueError('Incorrect function table count')
    return entries


def opaque_summary(original):
    # A rejected body can call any named entry even if its call syntax is
    # unfamiliar. Its own continuations can observe all registers.
    masked = '\n'.join(nv._mask(line) for line in original.splitlines())
    refs = {int(address, 16) for address in FUNCTION_REF.findall(masked)}
    tokens = tuple((('C', address), nv.ALLC) for address in sorted(refs))
    unknown_tail = bool(TAIL_SLOT.search(PROVED_TAIL.sub('', masked)))
    return {'in': (nv.ALLC, tokens), 'sites': [], 'locals': 0, 'plain': True}, unknown_tail


def solve_nvout(summaries):
    """Propagate register changes through calls and tails, including cycles."""
    outputs = {}
    callers = defaultdict(set)
    for address, summary in summaries.items():
        mask = summary.get('nvout', nv.ALL_NVG)
        if address in NV_RELOAD_DENY:
            mask = nv.ALL_NVG
        for cls, *_ in summary['sites']:
            kind = cls[0]
            if kind in ('C', 'T'):
                target = cls[1]
                if target not in summaries:
                    mask = nv.ALL_NVG
                else:
                    callers[target].add(address)
            elif kind in ('I', 'J', 'H', 'S'):
                mask = nv.ALL_NVG
        outputs[address] = mask
    pending = deque(address for address, mask in outputs.items() if mask)
    while pending:
        target = pending.popleft()
        for caller in callers[target]:
            mask = outputs[caller] | outputs[target]
            if mask != outputs[caller]:
                outputs[caller] = mask
                pending.append(caller)
    return outputs


def generate_program(inputs, table, output_dir, *, verify=False, overlays=None, keep_fifo_pack=False):
    """Stage final bodies, solve once, then resolve writeback sites."""
    overlays = overlays or {}
    entries = registry(table)
    summaries, reports = {}, {}
    opaque, references = set(), set()
    unknown_tail = False
    output_dir.mkdir(parents=True, exist_ok=True)
    input_paths = {path.resolve() for path in inputs.values()}
    if any((output_dir / f'ppu_recomp_{unit}.cpp').resolve() in input_paths for unit in inputs):
        raise ValueError('Refusing to overwrite an input unit')
    with tempfile.TemporaryDirectory(prefix='.staging-', dir=output_dir) as folder:
        stage = Path(folder)
        for unit, path in sorted(inputs.items()):
            source = path.read_text()
            definitions = Counter(int(a, 16) for a in DEFINITION.findall(source))
            recognized = Counter(int(m[1], 16) for m in FUNCTION.finditer(source))
            if not recognized or definitions != recognized:
                raise ValueError(f'Unaccounted definitions in unit {unit}')
            if any(n != 1 for n in recognized.values()) or recognized.keys() & summaries.keys():
                raise ValueError(f'Duplicate definitions in unit {unit}')
            pinned, patch = overlays.get(unit, (set(), None))
            if pinned - recognized.keys():
                raise ValueError(f'Unaccounted overlay addresses in unit {unit}')
            report = {'converted': 0, 'kept': 0, 'reasons': Counter(), 'pinned': len(pinned)}

            def mark_opaque(address, original):
                nonlocal unknown_tail
                summaries[address], unresolved = opaque_summary(original)
                opaque.add(address)
                unknown_tail |= unresolved

            def prepare(match):
                address, original = int(match[1], 16), match[2]
                references.update(int(a, 16) for a in FUNCTION_REF.findall(original))
                if unit == '083':
                    mark_opaque(address, original)
                    return match[0]
                if keep_fifo_pack and unit == '091' and match[1] in FIFO_PACK:
                    mark_opaque(address, original)
                    report['kept'] += 1
                    return match[0]
                original = lower_stack(original)
                try:
                    if address in pinned:
                        optimized = rewrite(original, match[1], {})
                        mark_opaque(address, original)
                    else:
                        optimized, summaries[address] = rewrite_body(
                            original, match[1], {}, live=True, verify=verify)
                    report['converted'] += 1
                except ValueError as error:
                    mark_opaque(address, original)
                    report['kept'] += 1
                    reason = str(error).split(' in ')[0]
                    if reason == 'Unsupported control flow':
                        reason = str(error).split(': ', 1)[1]
                    report['reasons'][reason] += 1
                    optimized = original
                return match[0][:match.start(2) - match.start()] + optimized + '}'

            prepared = FUNCTION.sub(prepare, source)
            if unit == '083':
                continue
            total = report['converted'] + report['kept']
            if report['converted'] < MIN_CONVERTED * total:
                raise ValueError(f"Unit {unit}: only {report['converted']} of {total} converted: {report['reasons']}")
            if patch:
                prepared = patch(prepared)
                patched = set()
                for match in FUNCTION.finditer(prepared):
                    address = int(match[1], 16)
                    if address not in pinned:
                        continue
                    patched.add(address)
                    final, unresolved = opaque_summary(match[2])
                    previous = summaries[address]
                    previous['in'] = (nv.ALLC, tuple(sorted(set(previous['in'][1]) | set(final['in'][1]))))
                    unknown_tail |= unresolved
                if patched != pinned:
                    raise ValueError(f'Unaccounted patched overlay addresses in unit {unit}')
            (stage / f'ppu_recomp_{unit}.cpp').write_text('#include "ppu_locals.h"\n' + prepared)
            reports[unit] = report

        for summary in summaries.values():
            references.update(cls[1] for cls, _ in summary['in'][1] if cls[0] in ('C', 'T'))
            references.update(cls[1] for cls, *_ in summary['sites'] if cls[0] in ('C', 'T'))
        missing = entries - summaries.keys()
        if missing:
            raise ValueError('Unaccounted entry addresses: ' + ', '.join(f'{a:08X}' for a in sorted(missing)[:10]))
        # An external callee can reenter any lifted function.
        unknown_tail |= bool(references - summaries.keys())
        needs = nv.solve(summaries, entries | (summaries.keys() if unknown_tail else set()),
                         opaque | (NV_RELOAD_DENY & summaries.keys()), {}, strict=True)
        nvout = solve_nvout(summaries)
        reloads = Counter(candidate=0, kept=0, dropped=0)
        counts = {kind: Counter(candidate=0, kept=0, dropped=0) for kind in WRITEBACK_MASKS}
        flag_merges = {kind: Counter(local_removed=0, writeback_removed=0) for kind in ('CR', 'XER')}
        whole_flags = 0
        for summary in summaries.values():
            if 'flag_merges' in summary:
                merges = summary['flag_merges']
                if merges is None:
                    whole_flags += 1
                else:
                    for kind, removed in merges.items():
                        flag_merges[kind]['local_removed'] += removed
        outputs = []
        for unit, report in reports.items():
            name = f'ppu_recomp_{unit}.cpp'
            file = stage / name

            def emit(match):
                address = int(match[1], 16)
                summary = summaries[address]
                # Only proved direct calls can omit volatile-vector writes.
                masks = [mask if site[0][0] == 'C' else mask | WRITEBACK_MASKS['VR']
                         for mask, site in zip(needs[address], summary['sites'], strict=True)]
                markers = [int(i) for i in nv.RE_MARK.findall(match[2])]
                expected = [i for i, (_, dirty, _, _) in enumerate(summary['sites'])
                            if dirty & summary['locals']]
                reload_sites = [int(i) for i in nv.RE_MARKG.findall(match[2])]
                if markers != expected or match[2].count('/*@NV') != len(markers) + len(reload_sites):
                    raise ValueError(f'Unaccounted writeback sites in func_{match[1]}')
                if reload_sites != list(summary.get('reload_gpr', ())):
                    raise ValueError(f'Unaccounted reload sites in func_{match[1]}')
                fixed = summary.get('syscall_gpr', 0)
                reloads['candidate'] += fixed
                reloads['kept'] += fixed
                if not (markers or reload_sites):
                    return match[0]
                for i in markers:
                    dirty = summary['sites'][i][1] & summary['locals']
                    for kind, group in WRITEBACK_MASKS.items():
                        candidate = dirty & group
                        counts[kind]['candidate'] += candidate.bit_count()
                        counts[kind]['kept'] += (candidate & masks[i]).bit_count()
                        counts[kind]['dropped'] += (candidate & ~masks[i]).bit_count()
                        if kind in flag_merges and candidate and not candidate & masks[i]:
                            if kind != 'CR' or not summary['fixed_cr'].get(i):
                                flag_merges[kind]['writeback_removed'] += 1
                return nv.expand(match[0], summary, masks, verify=verify,
                                 nvout=nvout, reload_counts=reloads)

            output = FUNCTION.sub(emit, file.read_text())
            if '/*@NV' in output:
                raise ValueError(f'Unresolved writeback marker in unit {unit}')
            file.write_text(output)
            info = file.with_suffix('.json')
            info.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')
            outputs.extend((file, info))

        reasons = Counter()
        for report in reports.values():
            reasons.update(report['reasons'])
        result = {
            'mode': 'verify' if verify else 'live',
            'units': len(reports),
            'entries': len(summaries),
            'registered': len(entries),
            'opaque_entries': len(opaque),
            'unknown_tail': unknown_tail,
            'converted': sum(r['converted'] for r in reports.values()),
            'kept': sum(r['kept'] for r in reports.values()),
            'reasons': reasons,
            'scalar_writebacks': {kind: group for kind, group in counts.items() if kind != 'VR'},
            'vector_writebacks': {'VR': counts['VR']},
            'nonvolatile_gpr_reloads': reloads,
            'flag_merges': flag_merges,
            'whole_flags': whole_flags,
        }
        report_file = stage / 'liveness.json'
        report_file.write_text(json.dumps(result, indent=2, sort_keys=True) + '\n')
        for file in (*outputs, report_file):
            file.replace(output_dir / file.name)
    return result


def program_overlays(recomp_dir, native_copy, menu_probe):
    from functools import partial
    import patch_boost_window as boost
    import patch_frame_step_scale as scale
    import patch_grid_hold as grid
    import patch_menu_probe as menu
    import patch_native_copy as copy

    def timing(source, unit, patches):
        for patch in patches:
            source = patch(source, unit)
        return source

    overlays = {}
    for unit in sorted(scale.SITES.keys() | boost.SITES.keys() | (set(menu.UNITS) if menu_probe else set())):
        pinned = scale.SITES.get(unit, {}).keys() | boost.SITES.get(unit, {}).keys()
        patches = []
        if unit in scale.SITES:
            patches.append(scale.patch)
        if unit in boost.SITES:
            patches.append(boost.patch)
        if menu_probe and unit in menu.UNITS:
            pinned |= menu.UNSCALED_SITES.get(unit, {}).keys()
            patches.append(menu.patch)
        overlays[unit] = ({int(a, 16) for a in pinned}, partial(timing, unit=unit, patches=patches))
    overlays['002'] = ({int(a, 16) for a in grid.DIGESTS}, grid.patch)
    native_patch = None
    if native_copy:
        original = (recomp_dir / 'ppu_recomp_091.cpp').read_text()
        native_patch = partial(copy.patch, original)
    overlays['091'] = ({int(NATIVE_COPY, 16)}, native_patch)
    return overlays


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--unit')
    parser.add_argument('--all', action='store_true', help='Convert every accepted function')
    parser.add_argument('--keep-fifo-pack', action='store_true', help='Keep the FIFO pack and refill verbatim')
    parser.add_argument('--input', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--mode', choices=('conservative', 'live', 'verify'), default='conservative')
    parser.add_argument('--recomp-dir', type=Path)
    parser.add_argument('--output-dir', type=Path)
    parser.add_argument('--input-unit', nargs=2, action='append', default=[])
    parser.add_argument('--native-copy', action='store_true')
    parser.add_argument('--menu-probe', action='store_true')
    args = parser.parse_args()
    if args.mode != 'conservative':
        if not args.recomp_dir or not args.output_dir or args.unit or args.input or args.output:
            parser.error('Whole-program modes require --recomp-dir and --output-dir')
        units = {f'{i:03d}': args.recomp_dir / f'ppu_recomp_{i:03d}.cpp' for i in range(96)}
        overrides = {unit: Path(path) for unit, path in args.input_unit}
        if overrides.keys() - units.keys() or len(overrides) != len(args.input_unit) or '083' not in overrides:
            parser.error('Supply unique --input-unit overrides including the final counting-wait unit 083')
        if set(args.recomp_dir.glob('ppu_recomp_[0-9]*.cpp')) != set(units.values()):
            parser.error('Expected original lifted units 000..095')
        units.update(overrides)
        table = (args.recomp_dir / 'ppu_recomp_table.cpp').read_text()
        result = generate_program(units, table, args.output_dir, verify=args.mode == 'verify',
                                  overlays=program_overlays(args.recomp_dir, args.native_copy, args.menu_probe),
                                  keep_fifo_pack=args.keep_fifo_pack)
        total = result['converted'] + result['kept']
        print(f"PPU locals {args.mode}: {result['units']} units, {result['converted']}/{total} "
              f"converted ({result['converted'] / total:.2%})")
        print(json.dumps(result, sort_keys=True))
        return
    if not args.unit or not args.input or not args.output:
        parser.error('Conservative mode requires --unit, --input and --output')
    if args.input.resolve() == args.output.resolve():
        parser.error('Refusing to overwrite the original lift')
    if not args.all and args.unit not in FUNCTIONS:
        parser.error(f'unit {args.unit} has no reviewed functions; use --all')
    output, report = (generate_all(args.input.read_text(), args.keep_fifo_pack) if args.all
                      else generate(args.input.read_text(), args.unit))
    if args.all and report['converted'] < MIN_CONVERTED * (report['converted'] + report['kept']):
        # The pass silently converted 0 functions for weeks once (#161).
        raise SystemExit(f"PPU locals: unit {args.unit}: only {report['converted']} of "
                         f"{report['converted'] + report['kept']} converted: {report['reasons']}")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(output)
    args.output.with_suffix('.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f'PPU locals: unit {args.unit}: ' + (f"{report['converted']} converted, {report['kept']} kept"
          if args.all else f'{len(report)} functions; original fallback retained'))


if __name__ == '__main__':
    main()
