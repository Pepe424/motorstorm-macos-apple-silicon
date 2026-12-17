#!/usr/bin/env python3
"""Insert the macOS FOV hook on the validated in-range camera angle path."""
import argparse
import hashlib
from pathlib import Path
import re

DIGEST = "b144434bae2a1807f993820d122c277f40448ce90b2885f6c7cb3406379b4dcc"
DECLARATION = 'extern "C" float motorstorm_adjust_fov_deg(float);\n'
# Hook only after func_0027AE30's TOC bounds checks (-0x2FF8 = 2.0, -0x2DF4 = 140.0)
# pass, so out-of-range sentinel inputs follow the game's unmodified branches.
ANCHOR = "        if (((ctx->cr >> 2) & 1)) goto loc_0027B5F0;\n"
HOOK = "        ctx->fpr[1] = motorstorm_adjust_fov_deg((float)ctx->fpr[1]);\n"


def patch(source):
    matches = list(re.finditer(
        r"^void func_0027AE30\(ppu_context\* ctx\) \{[\s\S]*?^\}\n",
        source, re.MULTILINE,
    ))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != DIGEST:
        raise ValueError("Camera function 0027AE30 changed; review before patching")
    match, = matches
    if match[0].count(ANCHOR) != 1:
        raise ValueError("Expected one camera angle load in 0027AE30")
    return source[:match.start()] + DECLARATION + match[0].replace(ANCHOR, ANCHOR + HOOK) + source[match.end():]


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
