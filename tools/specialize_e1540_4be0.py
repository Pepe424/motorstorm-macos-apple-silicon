#!/usr/bin/env python3
"""Install native ARM64 NEON fast path for e1540 0x4CC4/0x4BE0 on macOS.

The original lifted 0x4CC4 and 0x4BE0 bodies remain intact as fallback.
Generated game code stays in the build directory.
"""
import argparse
import hashlib
from pathlib import Path
import re

import specialize_spu_bi
from spu_lift_compat import old_form

ROOT = Path(__file__).resolve().parents[1]
MODULE = 'jobmod_aeb1309d94e0_e1540'
SHA256 = '975fb7a5e2f1ef91b9387bfc2707716b111429d3897d2b281079e7683c1515a0'
ENTRY_PC = 0x4CC4
START = re.compile(r'^void (jobmod_\w+_spu_func_([0-9A-F]{8}))\(spu_context\* ctx\) \{\n', re.M)
TOKENS = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|[{}]', re.S)


def definition_end(source, brace):
    depth = 0
    for token in TOKENS.finditer(source, brace):
        if token[0] == '{':
            depth += 1
        elif token[0] == '}':
            depth -= 1
            if depth == 0:
                return token.end()
    raise ValueError('Unclosed generated function')


def functions(source):
    result = {}
    for m in START.finditer(source):
        end = definition_end(source, m.end() - 2)
        pc = int(m[2], 16)
        if pc in result:
            raise ValueError('Duplicate generated entry')
        result[pc] = (source[m.start():end], m[1], m[2], source[m.end():end - 1])
    return result


def check_source(source):
    if hashlib.sha256(old_form(source).encode()).hexdigest() != SHA256:
        raise ValueError(f'{MODULE} changed; re-audit the native 0x4CC4/0x4BE0 contract')
    return source


def checked_source(path=None):
    source_path = Path(path) if path is not None else (ROOT / 'port/spu' / MODULE / 'spu_recomp.c')
    return check_source(source_path.read_text())


def generate(source, original_path=None, *, bi_original=None, bi_registry=None):
    del original_path
    if (bi_original is None) != (bi_registry is None):
        raise ValueError('BI original and registry must be supplied together')
    if bi_original is None:
        check_source(source)
    else:
        check_source(bi_original)
        expected_bi, _ = specialize_spu_bi.generate(bi_original, bi_registry)
        if source != expected_bi:
            raise ValueError('BI-fused e1540 does not match regenerated source')
    bodies = functions(source)
    if ENTRY_PC not in bodies or 0x4BE0 not in bodies or 0x4D28 not in bodies:
        raise ValueError('Missing expected 0x4CC4/0x4BE0/0x4D28 entry in e1540')
    m = bodies[ENTRY_PC]
    hook = (
        '#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON)\n'
        '    if (ms_e1540_4be0_enabled() && ms_e1540_4cc4_native(ctx)) {\n'
        '        ctx->pc = 0x4D28;\n'
        f'        g_spu_trampoline_fn = {MODULE}_spu_func_00004D28;\n'
        '        return;\n'
        '    }\n'
        '#endif\n'
    )
    replacement = f'void {m[1]}(spu_context* ctx) {{\n' + hook + m[3] + '}'
    if source.count(m[0]) != 1:
        raise ValueError('Ambiguous 0x4CC4 entry')
    out = source.replace(m[0], replacement, 1)
    return '#include "spu_e1540_4be0.h"\n' + out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--bi-original', type=Path)
    parser.add_argument('--bi-registry', type=Path)
    args = parser.parse_args()
    if (args.bi_original is None) != (args.bi_registry is None):
        parser.error('--bi-original and --bi-registry must be supplied together')
    if args.output.resolve() == args.input.resolve():
        parser.error('Refusing to overwrite input')
    if args.bi_original is None:
        out = generate(args.input.read_text())
    else:
        out = generate(args.input.read_bytes().decode('utf-8'),
                       bi_original=args.bi_original.read_text(),
                       bi_registry=args.bi_registry.read_text())
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(out)
    print('Native e1540 4CC4/4BE0: NEON hierarchy fast path installed; original retained')


if __name__ == '__main__':
    main()
