#!/usr/bin/env python3
"""Install checked native arithmetic regions and a bounded LS fill on macOS."""
import argparse
import hashlib
from pathlib import Path
import re

from specialize_e1cd90_neon import ASSIGN, FAST, MODULE as E1CD90, translate

E12230 = 'jobmod_be896a6374ba_e12230'
HASHES = {
    E1CD90: {
        0x144E4: ('f2c81927e1a200da84d303cb7b762310e9d3f02e7133ec19d3605819c7186af5',),
    },
    E12230: {
        # The macOS job-merge pipeline inlines 058D0. Also accept the raw lift
        # for builds with job merge disabled.
        0x51B8: ('79142a5686e9e06dbb631714aa9c757a99df5d9b184ccbe3d0c7f78578647e2c',
                 'e631f01dca28ac5f8e52c92c7d9f5c7ee0d8530716dadd6a311e1ae72dc59e62'),
        0x16320: ('b7ee7b3970054825089726efe42cb8e0570d46c7ff4dfca29769ab70f48d9761',),
    },
}
INCLUDE = '#include "spu_neon_leaves.h"\n'
GUARD = '#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON) && !SPU_LS_DIAGNOSTICS\n'
FP_GUARD = GUARD.rstrip() + ' && defined(MOTORSTORM_SPU_THREAD_RTZ)\n'
PURE = FAST | {
    'spu_a', 'spu_ai', 'spu_and', 'spu_andi', 'spu_ceqbi', 'spu_ceqi',
    'spu_cflts', 'spu_cgt', 'spu_csflt', 'spu_cwd', 'spu_fceq', 'spu_fcgt', 'spu_fcmgt',
    'spu_fi', 'spu_frest', 'spu_frsqest', 'spu_il', 'spu_ila', 'spu_ilhu', 'spu_iohl',
    'spu_ls_read128', 'spu_ori', 'spu_rotqby', 'spu_rotqbyi', 'spu_selb', 'spu_shli',
    'spu_shlqbyi', 'spu_shufb', 'spu_xor', 'spu_xsbh',
}
IGNORED = {'/* nop */;', '/* branch hint (ignored) */;'}


def function(source, module, pc):
    name = f'{module}_spu_func_{pc:08X}'
    found = re.findall(rf'^void {name}\(spu_context\* ctx\) \{{\n.*?^\}}\n', source, re.M | re.S)
    if len(found) != 1:
        raise ValueError(f'Expected one {name}')
    return found[0]


def arithmetic(body, pc):
    head, *lines, tail = body.splitlines(keepends=True)
    helpers, result = [], [head, FP_GUARD,
                          '        const int neon = ms_spu_neon_leaves_enabled() && ms_e1cd90_rtz();\n',
                          '#endif\n']
    start = 0
    fast = 0
    for i, line in enumerate(lines + [tail]):
        if line.strip() in IGNORED:
            continue
        op = ASSIGN.fullmatch(line.strip())
        if op and op[2] in PURE:
            fast += op[2] in FAST
            continue
        span = lines[start:i]
        if fast >= 2:
            helper = f'ms_spu_neon_{pc:08X}_{len(helpers)}'
            code = ''.join(line for line in span if line.strip() not in IGNORED)
            helpers.append(translate(pc, head + code + tail, (), None, region=helper))
            result.extend((FP_GUARD, f'        if (!neon || !{helper}(ctx)) {{\n', '#endif\n',
                           *span, FP_GUARD, '        }\n', '#endif\n'))
        else:
            result.extend(span)
        result.append(line)
        start, fast = i + 1, 0
    if not helpers:
        raise ValueError(f'0x{pc:X} has no native arithmetic regions')
    return FP_GUARD + ''.join(helpers) + '#endif\n' + ''.join(result)


def fill(body):
    head, rest = body.split('\n', 1)
    # Keep the original scheduler exit, including its target and PC.
    exit_line = body.splitlines(keepends=True)[-2]
    return (head + '\n' + GUARD + '        if (ms_spu_neon_leaves_enabled() && ms_spu_neon_fill(ctx))\n'
            + exit_line + '#endif\n' + rest)


def generate(source, module):
    replacements = {}
    for pc, hashes in HASHES[module].items():
        original = function(source, module, pc)
        if hashlib.sha256(original.encode()).hexdigest() not in hashes:
            raise ValueError(f'{module} 0x{pc:X} changed; re-audit its native regions')
        replacements[pc] = original
    for pc, original in replacements.items():
        source = source.replace(original, fill(original) if pc == 0x16320 else arithmetic(original, pc), 1)
    include = '#include "spu_helpers.h"\n'
    if source.count(include) != 1:
        raise ValueError('Expected one spu_helpers.h include')
    return source.replace(include, include + INCLUDE, 1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--module', choices=HASHES, required=True)
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if args.input.resolve() == args.output.resolve():
        parser.error('Refusing to overwrite input')
    with args.input.open(newline='') as source:
        out = generate(source.read(), args.module)
    args.output.write_text(out)


if __name__ == '__main__':
    main()
