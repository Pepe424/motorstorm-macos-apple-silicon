#!/usr/bin/env python3
"""Keep the 30 FPS contact support at shorter substeps in an out-of-tree macOS SPU source (#358)."""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = "jobmod_cf284ea1fded_e1CD90_spu_func_000123A0"
DIGEST = "7790c7e8f0af2e71c5c42077a71760008c17ecd15465dff87d136e8dbf2e9642"
INCLUDE = '#include <TargetConditionals.h>\n#include "physics_support.h"\n'
# 000123E4 splats the substep h into r15; r112 holds the iteration count N-1.
SPLAT = "        ctx->gpr[15] = spu_shufb(ctx->gpr[89], ctx->gpr[89], ctx->gpr[113]);\n"
SCALED = SPLAT + """\
#if !TARGET_OS_IPHONE
        if (motorstorm_physics_fix_enabled()) {
            const float scale = motorstorm_support_scale((int32_t)ctx->gpr[112]._u32[0]);
            if (scale != 1.0f) {
                u128 lanes;
                for (int i = 0; i < 4; i++) lanes._f32[i] = scale;
                ctx->gpr[15] = spu_fm(ctx->gpr[15], lanes);
            }
        }
#endif
"""


def patch(source):
    source = source.replace(INCLUDE, "").replace(SCALED, SPLAT)  # idempotent: start from the reviewed lift
    matches = list(re.finditer(rf"^void {FUNCTION}\(spu_context\* ctx\) \{{\n.*?^\}}\n", source, re.M | re.S))
    if len(matches) != 1:
        raise ValueError(f"Expected one {FUNCTION}")
    match = matches[0]
    if hashlib.sha256(match[0].encode()).hexdigest() != DIGEST or match[0].count(SPLAT) != 1:
        raise ValueError(f"{FUNCTION} changed; review its substep splat")
    return (source[:match.start()] + INCLUDE + match[0].replace(SPLAT, SCALED) + source[match.end():])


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
