#!/usr/bin/env python3
"""Give func_00D18624 (the game's AltiVec copy) a native fast path.

Runs on unit 091 after the PPU locals pass, in place: the final body becomes
ms_lifted_00D18624 and func_00D18624 tries ms_native_copy_00D18624
(port/ppu_native_copy.h) first. The guard pins the original lifted body, the
one port/tests/test_native_copy.cpp checks the native copy against.
"""
import argparse
import hashlib
from pathlib import Path
import specialize_ppu_locals as p

ADDRESS = '00D18624'
SIGNATURE = f'void func_{ADDRESS}(ppu_context* ctx) {{\n'
# Lifted body as of upstream ps3recomp e85647a3 (reviewed: head bytes, 16-byte
# lvx/vperm/stvx blocks, tail bytes; no calls).
LIFTED_SHA256 = '6767d95118b07235db784a46bb6f0d394886d8c026a4be8ac8bd7a78934ed8da'


def patch(original_source, output):
    lifted = p.body(original_source, ADDRESS)
    if hashlib.sha256(lifted.encode()).hexdigest() != LIFTED_SHA256:
        raise ValueError(f'func_{ADDRESS} changed; re-run tools/test_native_copy.py before updating')
    if output.count(SIGNATURE) != 1:
        raise ValueError(f'Expected one func_{ADDRESS} definition')
    start = output.index(SIGNATURE)
    end = output.index('\n}\n', start) + 3
    renamed = output[start:end].replace(SIGNATURE, f'static void ms_lifted_{ADDRESS}(ppu_context* ctx) {{\n', 1)
    wrapper = (f'{SIGNATURE}    if (!ms_native_copy_{ADDRESS}(ctx)) ms_lifted_{ADDRESS}(ctx);\n}}\n')
    return output[:start] + '#include "ppu_native_copy.h"\n' + renamed + wrapper + output[end:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--original', type=Path, required=True, help='lifted ppu_recomp_091.cpp')
    parser.add_argument('--file', type=Path, required=True, help='generated unit to patch in place')
    args = parser.parse_args()
    args.file.write_text(patch(args.original.read_text(), args.file.read_text()))


if __name__ == '__main__':
    main()
