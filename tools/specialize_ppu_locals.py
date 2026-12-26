#!/usr/bin/env python3
"""iOS pilot: register locals and conservative may-dirty writeback.

Uses the pinned MIT DOD3 pass, without its ABI liveness, frame/memory rewrites,
flag splitting, or nonvolatile-register assumptions. Every converted register
is reloaded after a call. Unknown inputs fail closed; originals remain in the
generated unit behind MOTORSTORM_PPU_LOCALS=0. Never edits a lifted input.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re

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


def body(source, address):
    found = [m for m in FUNCTION.finditer(source) if m[1] == address]
    if len(found) != 1:
        raise ValueError(f'Expected exactly one func_{address}')
    return found[0][2]


MM_SNAP = '    PPU_MM_SNAP\n'


def rewrite(original, address, stats=None):
    # The lifter opens each body with PPU_MM_SNAP (declares _mm, no semicolon);
    # the upstream parser rejects it, so keep it ahead of the locals instead.
    snap = original.startswith(MM_SNAP)
    if snap:
        original = original[len(MM_SNAP):]
    # The upstream parser knows the lifter's statement grammar, not arbitrary
    # C++. Do not let a new context observer, escaped alias or helper slip by.
    masked = '\n'.join(nv._mask(line) for line in original.splitlines())
    names = set(re.findall(r'\b([A-Za-z_]\w*)\s*\(', masked))
    unknown = {n for n in names if n not in PURE_HELPERS | TRANSFERS
               and not re.fullmatch(r'func_[0-9A-F]{8}', n)}
    if unknown:
        raise ValueError(f'Unreviewed helpers in {address}: {sorted(unknown)}')
    residual = re.sub(r'ctx->(?:gpr|fpr|vr)\[\d+\]|ctx->(?:cr|xer|ctr|lr|vscr)\b', '', masked)
    residual = re.sub(r'\b(?:func_[0-9A-F]{8}|DRAIN_TRAMPOLINE|ps3_indirect_call|lv2_syscall)\(ctx\)', '', residual)
    residual = re.sub(r'ps3_hle_call\(0x[0-9A-Fa-f]+u?, ctx\)', '', residual)
    if re.search(r'\bctx\b', residual):
        raise ValueError(f'Unreviewed context use in {address}')
    if re.search(r'\b(?:r\d+|f\d+|v\d+|cr|xer|ctr)\b', residual):
        raise ValueError(f'Local name collision in {address}')
    # Every register is observable at transfers; no dead-register elimination.
    sets = [set(map(int, re.findall(r'ctx->' + kind + r'\[(\d+)\]', masked)))
            for kind in ('gpr', 'fpr', 'vr')]
    sprs = set(re.findall(r'ctx->(cr|xer|ctr)\b', masked))
    regs = nv.Regs(*sets, sprs)
    reload = ' '.join(f'{regs.local(k)} = {regs.file(k)};' for k in regs.keys)
    result, _ = nv.rewrite(original.splitlines(), int(address, 16), *sets, sprs,
                           '    ' + regs.decl(), reload, stats=stats, live=False)
    if result is None:
        raise ValueError(f'Unsupported control flow in {address}: {stats}')
    return (MM_SNAP if snap else '') + '\n'.join(result) + '\n'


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
        if keep_fifo_pack and address in {'00D2F680', '00D2F838'}:
            report['kept'] += 1
            return m[0]
        original = STACK_ACCESS.sub(r'vm_stack_\1\2(\3', original)
        original = TOC_READ.sub(r'vm_stack_read\1(\2', original)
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--unit', required=True)
    parser.add_argument('--all', action='store_true', help='Convert every accepted function')
    parser.add_argument('--keep-fifo-pack', action='store_true', help='Keep the FIFO pack and refill verbatim')
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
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
