#!/usr/bin/env python3
"""Insert the GroundRush range hook after deserialization in both loaders."""
import argparse
import hashlib
from pathlib import Path
import re

LOADERS = (
    ("00736638", "00736ABC", "081606e2e3b4f17738052d8669c5fb87da7c49d22ecd4c318dd00b7dfcc21a89"),
    ("00737258", "007376DC", "55f7bae3ba31993735acc8f93b2ca0bbe8d1d0dd16d38f97e4016a6e54e6b8f5"),
)
DECLARATION = 'extern "C" void motorstorm_scale_detail_distance(uint32_t);\n'
HOOK = "        motorstorm_scale_detail_distance((uint32_t)ctx->gpr[23]);\n"


def patch(source):
    for index, (function, pc, digest) in enumerate(LOADERS):
        matches = list(re.finditer(
            rf"^void func_{function}\(ppu_context\* ctx\) \{{[\s\S]*?^\}}\n",
            source, re.MULTILINE,
        ))
        if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != digest:
            raise ValueError(f"GroundRush loader {function} changed; review before patching")
        match, = matches
        anchor = (
            f"        ctx->lr = 0x{pc}; ps3_indirect_call(ctx); DRAIN_TRAMPOLINE(ctx);\n"
            "        ctx->gpr[2] = vm_read64(ctx->gpr[1] + 0x28);\n"
        )
        if match[0].count(anchor) != 1:
            raise ValueError(f"Expected one GroundRush read return at {pc}")
        declaration = DECLARATION if index == 0 else ""
        source = source[:match.start()] + declaration + match[0].replace(anchor, anchor + HOOK) + source[match.end():]
    return source


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    patched = patch(args.input.read_text())
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(patched)


if __name__ == "__main__":
    main()
