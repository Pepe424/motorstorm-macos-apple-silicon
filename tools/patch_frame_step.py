#!/usr/bin/env python3
"""Route the game's fixed frame step through motorstorm_fixed_delta after lifting.

func_006F5808 advances each game timer; a timer whose config has mode 0
(config +0x1C) copies the config's fixed step (config +0x00, set by
func_006F4DCC to 1000000 * vblanks_per_frame / refresh_rate * time_scale us,
33333 at the original 30 FPS) whatever the frame really took. The host hook
rescales that copy to the real frame time when the frame cap is lifted
(MOTORSTORM_FRAME_VBLANKS). The race lobby's frame counter, which times the
pre-race countdown, is routed through motorstorm_frame_ticks the same way.
"""
import argparse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SIGNATURE = "void func_006F5808(ppu_context* ctx) {"
DECLARATION = 'extern "C" void motorstorm_fixed_delta(uint32_t, uint32_t);\n'
ANCHOR = "        ctx->lr = 0x006F5880; func_006F374C(ctx); DRAIN_TRAMPOLINE(ctx);\n"
HOOK = "        motorstorm_fixed_delta((uint32_t)ctx->gpr[31], (uint32_t)ctx->gpr[4]);\n"


LOBBY_SIGNATURE = "void func_00412D6C(ppu_context* ctx) {"
LOBBY_DECLARATION = 'extern "C" uint32_t motorstorm_frame_ticks(void);\n'
LOBBY_ANCHOR = ("        ctx->gpr[9] = ctx->gpr[9] + (int64_t)(1);\n"
                "        vm_write32(ctx->gpr[22] + 0x70, ctx->gpr[9]);\n")
LOBBY_HOOK = LOBBY_ANCHOR.replace("(int64_t)(1)", "(int64_t)motorstorm_frame_ticks()")


def patch_deathcam(source):
    """Shorten the crash camera timeout and retain the guest's exit sequence."""
    signature = "void func_001A0FDC(ppu_context* ctx) {"
    original = (
        "        ctx->gpr[9] = (int64_t)(int32_t)((uint32_t)0x4170 << 16);\n"
        "        vm_write32(ctx->gpr[31] + 0x80, ctx->gpr[0]);\n"
        "        ctx->gpr[3] = ppc_rldicl(ctx->gpr[3], 0, 32);\n"
        "        vm_write32(ctx->gpr[31] + 0x84, ctx->gpr[9]);\n"
    )
    shortened = original.replace("0x4170", "0x40A0")  # Float 15.0 -> 5.0 seconds.
    if source.count(signature) != 1:
        raise ValueError("Expected one generated DeathCam constructor")
    start = source.index(signature)
    end = source.index("\n}", start)
    body = source[start:end]
    if body.count(shortened) == 1 and original not in body:
        return source
    if body.count(original) != 1 or shortened in body:
        raise ValueError("Generated DeathCam constructor changed; review before patching")
    return source[:start] + body.replace(original, shortened, 1) + source[end:]


def patch_lobby(source):
    """func_00412D6C adds 1 per update to the race lobby's frame counter
    (+0x70), from which the countdown digits and GO are derived at 30 per
    second; route the increment through motorstorm_frame_ticks."""
    if source.count(LOBBY_SIGNATURE) != 1:
        raise ValueError("Expected one generated race-lobby update function")
    start = source.index(LOBBY_SIGNATURE)
    end = source.index("\n}", start)
    body = source[start:end]
    if LOBBY_HOOK in body:
        return source
    if body.count(LOBBY_ANCHOR) != 1:
        raise ValueError("Generated race-lobby update changed; review before patching")
    body = body.replace(LOBBY_ANCHOR, LOBBY_HOOK, 1)
    return source[:start] + LOBBY_DECLARATION + body + source[end:]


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
    parser.add_argument("--lobby-source", type=Path,
                        default=ROOT / "port/recompiled/ppu_recomp_044.cpp")
    parser.add_argument("--unit", choices=("031", "044", "058"),
                        help="Single translation unit to emit into --output")
    parser.add_argument("--input", type=Path, help="Input path when using --unit")
    parser.add_argument("--output", type=Path, help="Output path when using --unit")
    parser.add_argument("--check", action="store_true", help="Verify without writing")
    args = parser.parse_args()
    if args.unit:
        if not args.input or not args.output:
            parser.error("--unit requires --input and --output")
        fn = {"031": patch_deathcam, "044": patch_lobby, "058": patch}[args.unit]
        after = fn(args.input.read_text())
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(after)
        return
    for path, fn, name in ((args.source, patch, "Frame-step hook"),
                           (args.lobby_source, patch_lobby, "Race-lobby tick hook")):
        before = path.read_text()
        after = fn(before)
        if args.check:
            if before != after:
                raise SystemExit(f"{name} needs to be applied")
            print(f"{name} verified.")
        elif before != after:
            path.write_text(after)
            print(f"Applied {name[0].lower() + name[1:]}.")
        else:
            print(f"{name} already present.")


if __name__ == "__main__":
    main()
