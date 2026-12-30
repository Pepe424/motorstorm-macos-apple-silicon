#!/usr/bin/env python3
"""Install native ARM64 NEON bodies for e1CD90 0x1CA70 and 0x1D008 on macOS (#51).

Runs after patch_spu_support.py. Each audited lifted body is translated, one
operation at a time, into straight-line NEON on locals (port/spu_e1cd90_neon.h);
the original body stays in place as the fallback. Generated game code stays in
the build directory.
"""
import argparse
import hashlib
from pathlib import Path
import re

from spu_lift_compat import old_form

MODULE = 'jobmod_cf284ea1fded_e1CD90'

# PC: (SHA-256 of the lifted function, fi sites in order, early exit to leave to the lifted body).
# fi modes, for e = fi(x, estimate(x)):
#   splat  every word of x is equal, so word 0 is computed once.
#   word0  only word 0 of the divide reaches a live register or local store
#          (it ends in a cwd insert and every intermediate is overwritten).
#   zero   e is masked to 0 where x == 0. The lifted e is exponent 255 there, but
#          its only uses are s = e*x and c - e*s, which are 0 and c either way,
#          and e itself is overwritten.
FUNCTIONS = {
    0x1CA70: ('4ac8fc3d52077f707d26b15b1fed976fa64f5273512f3d1a96a97b010ea9ec38',
              ['word0', 'zero', 'splat', 'splat', 'splat'], 0x1D198),
    0x1D008: ('e69dbb170d3a02b0b26e4dfb40f4a693c6e46ab47404ca445e3e1c0efb1d5e7e', ['zero', 'splat'], None),
}

GPR = re.compile(r'ctx->gpr\[(\d+)\]')
ASSIGN = re.compile(r'ctx->gpr\[(\d+)\] = (spu_\w+)\((.*)\);')
STORE = re.compile(r'spu_ls_write128\(ctx, (.*), ctx->gpr\[(\d+)\]\);')
EXIT = re.compile(r'(?:if \(ctx->gpr\[(\d+)\]\._u32\[0\] == 0\) )?'
                  r'\{ ctx->pc = 0x([0-9A-F]+); g_spu_trampoline_fn = (\w+); return; \}')
FAST = {'spu_fa', 'spu_fs', 'spu_fm', 'spu_fma', 'spu_fnms'}
MOVES = {'spu_rotqbyi', 'spu_shlqbyi', 'spu_ori'}
OTHER = {'spu_ai', 'spu_ceqi', 'spu_cwd', 'spu_cwx', 'spu_fcgt', 'spu_fceq', 'spu_frest',
         'spu_frsqest', 'spu_fsm', 'spu_xor'}


def name(pc):
    return f'{MODULE}_spu_func_{pc:08X}'


def function(source, pc):
    found = re.findall(rf'^void {name(pc)}\(spu_context\* ctx\) \{{\n.*?^\}}\n', source, re.M | re.S)
    if len(found) != 1:
        raise ValueError(f'Expected one {name(pc)}')
    return found[0]


class Value:
    """What is known about one register's words."""
    def __init__(self, safe=False, scalar=False, control=None, clean=False):
        self.checked = [safe]   # no word can have exponent 255; shared by copies and rotations
        self.clean = clean      # no word of rN is subnormal or -0
        self.ready = clean      # the same for its float copy wN
        self.scalar = scalar    # word 0 matters; the rest is whatever sat next to it in memory
        self.control = control  # shufb control: 'splat', 'insert', 'loaded'; or 'word' for equal words

    @property
    def safe(self):
        return self.checked[0]


def translate(pc, body, fi_modes, early_exit, region=None):
    """Lifted function text -> native function text."""
    fi_modes = list(fi_modes)
    regs, live_in, written, out = {}, [], [], []
    stores, exits = 0, 0

    def use(reg):
        if reg not in regs:
            regs[reg] = Value()
            live_in.append(reg)
        return regs[reg]

    def text(expr):
        for reg in GPR.findall(expr):
            use(int(reg))
        expr = re.sub(r'ctx->gpr\[(\d+)\]\._u32\[0\]', r'vgetq_lane_u32(r\1, 0)', expr)
        return GPR.sub(r'spu__nv_u128(r\1)', expr)

    def define(reg, value, expr, fast=False):
        regs[reg] = value
        if reg not in written:
            written.append(reg)
        # wN is the raw float result for further float ops; rN has the SPU's +0.
        out.append(f'w{reg} = {expr}; r{reg} = ' + (f'ms_e1cd90_canon(w{reg});' if fast else f'w{reg};'))

    for line in body.splitlines()[1:-1]:
        line = line.strip()
        if line == '/* nop */;':
            continue
        if m := EXIT.fullmatch(line):
            test, target = m[1], int(m[2], 16)
            if m[3] != name(target):
                raise ValueError(f'Unexpected exit {line}')
            if test and target == early_exit:
                out.append(f'if (vgetq_lane_u32(r{test}, 0) == 0) goto bail;')
                early_exit = None
                continue
            exits += 1
            code = f'next_pc = 0x{target:X}; next = {name(target)};'
            out.append(f'if (vgetq_lane_u32(r{test}, 0) == 0) {{ {code} }} else' if test else f'{{ {code} }}')
            continue
        if exits:
            raise ValueError('Only exits may follow an exit')
        if m := STORE.fullmatch(line):
            if any('goto bail' in statement for statement in out):
                raise ValueError('The bail path must undo every store')
            address, src = text(m[1]), int(m[2])
            use(src)
            out.append(f'const uint32_t at{stores} = {address}; const u128 was{stores} = '
                       f'spu_ls_read128(ctx, at{stores}); spu_ls_write128(ctx, at{stores}, spu__nv_u128(r{src}));')
            stores += 1
            continue
        m = ASSIGN.fullmatch(line)
        if not m:
            raise ValueError(f'Unsupported statement {line}')
        dest, op, args = int(m[1]), m[2], m[3]
        sources = [int(reg) for reg in GPR.findall(args)]
        values = [use(reg) for reg in sources]
        if op in FAST:
            if not region and any(v.scalar and not v.safe for v in values):
                # Neighbouring words may be integers: use the full exact helper.
                define(dest, Value(scalar=True, clean=True), f'ms_e1cd90_v(ms_thread_{op[4:]}({text(args)}))')
                continue
            for reg, value in zip(sources, values):
                if not value.safe:
                    out.append(f'ms_e1cd90_operand(&seen, r{reg});')
                    value.checked[0] = True
                if not value.ready:
                    out.append(f'w{reg} = ms_e1cd90_canon(r{reg});')
                    value.ready = True
            operands = ', '.join(f'w{reg}' for reg in sources)
            define(dest, Value(safe=True, clean=True), f'ms_e1cd90_{op[4:]}(&seen, {operands})', fast=True)
        elif op in MOVES and (not region or int(args.split(', ')[1]) == 0
                              or (op == 'spu_rotqbyi' and int(args.split(', ')[1]) % 4 == 0)):
            value, amount = values[0], int(args.split(', ')[1])
            if amount == 0:
                expr, control = f'r{sources[0]}', value.control
            elif op == 'spu_rotqbyi' and amount % 4 == 0:
                expr, control = f'vextq_u32(r{sources[0]}, r{sources[0]}, {amount // 4})', None
            else:
                raise ValueError(f'Unsupported move {line}')
            moved = Value(scalar=value.scalar, control=control, clean=value.clean)
            moved.checked = value.checked
            define(dest, moved, expr)
            if moved.control == 'loaded':
                out.append(f'c{dest} = c{sources[0]};')
        elif region:
            # Regions allow arbitrary SHUFB controls and live-in bits. An
            # integer operation may synthesize a fresh FP exponent.
            if op == 'spu_shufb':
                op = 'ms_spu_shufb_neon'
            define(dest, Value(), f'ms_e1cd90_v({op}({text(args)}))')
        elif op == 'spu_fi':
            mode, x = fi_modes.pop(0), sources[0]
            estimates = [e for e in re.findall(r'/\* (\w+) (\d+) -> (\d+) \*/', '\n'.join(out))
                         if int(e[2]) == sources[1]]
            estimate, of, _ = estimates[-1]
            if int(of) != x or (mode == 'splat' and values[0].control != 'word'):
                raise ValueError(f'Unexpected interpolation {line}')
            if mode == 'zero':
                define(dest, Value(clean=True), f'vandq_u32(MS_E1CD90_FI4({estimate}, r{x}), vtstq_u32(r{x}, r{x}))')
            else:
                define(dest, Value(clean=True), f'MS_E1CD90_FI0({estimate}, r{x})')
        elif op == 'spu_shufb':
            a, b, control = sources
            kind = values[2].control
            merged = Value(values[0].safe and values[1].safe, values[0].scalar or values[1].scalar,
                           clean=values[0].clean and values[1].clean)
            if kind == 'splat' and a == b:
                define(dest, Value(values[0].safe, control='word', clean=values[0].clean), f'vdupq_laneq_u32(r{a}, 0)')
            elif kind == 'insert':
                define(dest, merged, f'ms_e1cd90_insert(r{a}, r{b}, r{control})')
            elif kind == 'loaded':
                define(dest, merged, f'ms_e1cd90_shufb(r{a}, r{b}, c{control})')
            else:
                raise ValueError(f'Unknown shuffle control {line}')
        elif op == 'spu_ls_read128':
            loaded = re.fullmatch(r'ctx, 0x210[678]0', args)
            define(dest, Value(control='loaded' if loaded else None), f'ms_e1cd90_v({op}({text(args)}))')
            if loaded:
                out.append(f'c{dest} = ms_e1cd90_control(&seen, r{dest});')
        elif op == 'spu_selb':
            define(dest, Value(values[0].safe and values[1].safe, values[0].scalar or values[1].scalar,
                               clean=values[0].clean and values[1].clean),
                   f'vbslq_u32(r{sources[2]}, r{sources[1]}, r{sources[0]})')
        elif op == 'spu_rotqby':
            define(dest, Value(scalar=True), f'ms_e1cd90_v({op}({text(args)}))')
        elif op in ('spu_il', 'spu_ila', 'spu_ilhu', 'spu_iohl'):
            if op == 'spu_ilhu' and int(args, 16) & 0x7f80 == 0x7f80:
                raise ValueError(f'Exponent 255 constant {line}')
            control = 'splat' if (op, args) == ('spu_ila', '0x10203') else None
            define(dest, Value(safe=True, control=control), f'ms_e1cd90_v({op}({text(args)}))')
        elif op in OTHER:
            value = Value(scalar=op == 'spu_xor' and any(v.scalar for v in values),
                          control='insert' if op in ('spu_cwd', 'spu_cwx') else None)
            define(dest, value, f'ms_e1cd90_v({op}({text(args)}))')
            if op in ('spu_frest', 'spu_frsqest'):
                out[-1] += f' /* {op} {sources[0]} -> {dest} */'
        else:
            raise ValueError(f'Unsupported operation {line}')
    if early_exit is not None or fi_modes or (not region and not exits):
        raise ValueError(f'0x{pc:X} no longer matches its audited shape')

    used = sorted(regs)
    declare = ', '.join(f'r{r}, w{r}' for r in used)
    controls = ', '.join(f'c{r}' for r in sorted({int(r) for r in re.findall(r'\bc(\d+) =', '\n'.join(out))}))
    lines = ([] if region else ['uint32_t next_pc; void (*next)(spu_context*);',
                                'if (!ms_e1cd90_rtz()) return 0;'])
    lines += ['ms_e1cd90_range seen = {vdupq_n_u32(0), vdupq_n_u32(~0u)};',
             f'uint32x4_t {declare};', *([f'uint8x16_t {controls};'] if controls else []),
             *(f'r{r} = w{r} = vld1q_u32(ctx->gpr[{r}]._u32);' for r in live_in), *out,
             'if (!ms_e1cd90_exact(seen)) goto bail;',
             *(f'vst1q_u32(ctx->gpr[{r}]._u32, r{r});' for r in written),
             *([] if region else ['ctx->pc = next_pc; g_spu_trampoline_fn = next;']), 'return 1;']
    # Undo in reverse order: two stores may hit the same quadword.
    undo = [f'spu_ls_write128(ctx, at{i}, was{i});' for i in reversed(range(stores))]
    tail = ['bail:', *undo, 'return 0;']
    helper = region or f'ms_e1cd90_native_{pc:08X}'
    return (f'static __attribute__((noinline)) int {helper}(spu_context* ctx) {{\n'
            + ''.join(line + '\n' if line.endswith(':') else f'    {line}\n' for line in lines + tail) + '}\n')


def generate(source):
    out = source
    for pc, (digest, fi_modes, early_exit) in FUNCTIONS.items():
        original = function(source, pc)
        lifted = old_form(original)
        if hashlib.sha256(lifted.encode()).hexdigest() != digest:
            raise ValueError(f'{name(pc)} changed; re-audit its native body')
        head, rest = original.split('\n', 1)
        hooked = ('#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON) && !SPU_LS_DIAGNOSTICS\n'
                  + translate(pc, lifted, fi_modes, early_exit) + '#endif\n' + head + '\n'
                  '#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON) && !SPU_LS_DIAGNOSTICS\n'
                  f'        if (ms_e1cd90_neon_enabled() && ms_e1cd90_native_{pc:08X}(ctx)) return;\n'
                  '#endif\n' + rest)
        out = out.replace(original, hooked, 1)
    include = '#include "spu_helpers.h"\n'
    if out.count(include) != 1:
        raise ValueError('Expected one spu_helpers.h include')
    return out.replace(include, include + '#include "spu_e1cd90_neon.h"\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if args.output.resolve() == args.input.resolve():
        parser.error('Refusing to overwrite input')
    out = generate(args.input.read_text())
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(out)
    print('Native e1CD90 1CA70/1D008: NEON bodies installed; originals retained')


if __name__ == '__main__':
    main()
