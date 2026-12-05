#!/usr/bin/env python3
"""Route the game's fixed frame step through motorstorm_fixed_delta after lifting.

func_006F5808 advances each game timer; a timer whose config has mode 0
(config +0x1C) copies the config's fixed step (config +0x00, set by
func_006F4DCC to 1000000 * vblanks_per_frame / refresh_rate * time_scale us,
33333 at the original 30 FPS) whatever the frame really took. The host hook
rescales that copy to the real frame time when the frame cap is lifted
(MOTORSTORM_FRAME_VBLANKS).
"""
import argparse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SIGNATURE = "void func_006F5808(ppu_context* ctx) {"
DECLARATION = 'extern "C" void motorstorm_fixed_delta(uint32_t, uint32_t);\n'
ANCHOR = "        ctx->lr = 0x006F5880; func_006F374C(ctx); DRAIN_TRAMPOLINE(ctx);\n"
HOOK = "        motorstorm_fixed_delta((uint32_t)ctx->gpr[31], (uint32_t)ctx->gpr[4]);\n"


def patch(source):
    if source.count(SIGNATURE) != 1:
        raise ValueError("Expected one generated timer-update function")
    start = source.index(SIGNATURE)
    end = source.index("\n}", start)
    body = source[start:end]
    if ANCHOR + HOOK in body:
        return source
    # r31 = timer + 0x10 (its delta) and r4 = config at the copy.
    if body.count(ANCHOR) != 1 or "ctx->gpr[31] = ctx->gpr[30] + (int64_t)(0x10);" not in body:
        raise ValueError("Generated timer-update function changed; review before patching")
    body = body.replace(ANCHOR, ANCHOR + HOOK, 1)
    return source[:start] + DECLARATION + body + source[end:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path,
                        default=ROOT / "port/recompiled/ppu_recomp_058.cpp")
    parser.add_argument("--check", action="store_true", help="Verify without writing")
    args = parser.parse_args()
    before = args.source.read_text()
    after = patch(before)
    if args.check:
        if before != after:
            raise SystemExit("Frame-step hook needs to be applied")
        print("Frame-step hook verified.")
    elif before != after:
        args.source.write_text(after)
        print("Applied frame-step hook.")
    else:
        print("Frame-step hook already present.")


if __name__ == "__main__":
    main()
