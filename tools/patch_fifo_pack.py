#!/usr/bin/env python3
"""Add the guarded full-packet path to an audited lift of unit 091."""
import argparse
import hashlib
from pathlib import Path

import specialize_ppu_locals as locals_pass


HASHES = {
    '00D2F680': 'af69d4cf4f3f206b30f1badcf143f28ca6ac0973a22e28db70765cd3960aace2',
    '00D2F838': '32029d329a9b964202109c8fa4707e60dee83365ab0ed47fc11766570d37a4c6',
}
ENTRY = 'loc_00D2F6B8:\n'
NEXT = '        if ((--ctx->ctr != 0)) goto loc_00D2F6B8;\nloc_00D2F7D8:\n'
HOOK = '''#if !TARGET_OS_IPHONE
        if (ms_fifo_pack(ctx, _mm)) goto loc_fifo_pack_next;
#endif
'''


def patch(source):
    definitions = {}
    for match in locals_pass.FUNCTION.finditer(source):
        address = match[1]
        if address not in HASHES:
            continue
        if address in definitions or hashlib.sha256(match[0].encode()).hexdigest() != HASHES[address]:
            raise ValueError(f'Unmatched or duplicate func_{address}. Re-audit the lift before updating.')
        definitions[address] = match
    if definitions.keys() != HASHES.keys():
        raise ValueError('Missing audited FIFO pack or refill definition')
    match = definitions['00D2F680']
    if source.count(ENTRY) != 1 or source.count(NEXT) != 1 or 'loc_fifo_pack_next' in source:
        raise ValueError('Ambiguous FIFO pack loop markers in unit 091')
    definition = match[0].replace(ENTRY, ENTRY + HOOK).replace(
        NEXT, '#if !TARGET_OS_IPHONE\nloc_fifo_pack_next:\n#endif\n' + NEXT)
    header = '#include <TargetConditionals.h>\n#if !TARGET_OS_IPHONE\n#include "ppu_fifo_pack.h"\n#endif\n'
    return source[:match.start()] + header + definition + source[match.end():]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if args.input.resolve() == args.output.resolve():
        parser.error('Refusing to overwrite the original lift')
    output = patch(args.input.read_text())
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(output)


if __name__ == '__main__':
    main()
