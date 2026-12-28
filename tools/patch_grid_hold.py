#!/usr/bin/env python3
"""Make the grid hold's vertical creep frame-rate independent in out-of-tree macOS PPU sources (#358)."""
import argparse
import hashlib
from pathlib import Path
import re

from patch_frame_step_scale import END_GUARD, INCLUDE as TARGET_INCLUDE, RETAIL, find_function, locals_form, macos_only

LEGACY_INCLUDE = '#include "physics_support.h"\n'
INCLUDE = TARGET_INCLUDE + macos_only(LEGACY_INCLUDE)
SETTER = "void func_0007F734(ppu_context* ctx) {\n"
KEEP_SETTER = "static void func_0007F734_keep(ppu_context* ctx, float motorstorm_keep) {\n"
WRAPPER = "void func_0007F734(ppu_context* ctx) {\n    func_0007F734_keep(ctx, 0.0f);\n}\n"
SKIP = "cr >> 1) & 1)) goto loc_0007F98C;\n"
KEEP_SKIP = "cr >> 1) & 1) && !(motorstorm_keep > 0.0f)) goto loc_0007F98C;\n"
# After the getter at 0007F884: r31 = current velocity, r29 = the caller's input.
KEEP_Y = """\
        if (motorstorm_keep > 0.0f) {
            uint32_t velocity[4], input[4];
            for (uint32_t i = 0; i < 4; i++) {
                velocity[i] = vm_read32(ctx->gpr[31] + 4 * i);
                input[i] = vm_read32(ctx->gpr[29] + 4 * i);
            }
            motorstorm_hold_velocity(velocity, input, motorstorm_keep);
            for (uint32_t i = 0; i < 4; i++) vm_write32(ctx->gpr[31] + 4 * i, velocity[i]);
        }
"""
HOLD = "void func_0008BBF8(ppu_context* ctx) {\n"
STEP = "        double motorstorm_hold_step = 0.0;\n"
# 0008C808 adds the frame seconds in f1 to the hold timer.
ADD = "        ctx->fpr[31] = ppu_fp_single(ppu_fadd(ctx->fpr[31], ctx->fpr[1]));\n"
SAVE = "        motorstorm_hold_step = ctx->fpr[1];\n"
CALL = " func_0007F734(ctx);"
# 0008C85C: f13 is the stored timer.
KEEP_CALL = (" func_0007F734_keep(ctx, motorstorm_physics_fix_enabled()"
             " ? motorstorm_hold_keep((float)ctx->fpr[13], (float)motorstorm_hold_step) : 0.0f);")

# Function hashes cover the original lift and the --all PPU locals form.
DIGESTS = {
    "0007F734": ("a31837d81df07c3f00a3e0adb432fd94e080f39bb55d7029f400ad0c55ae145b",
                 "fc0bccc7f7c08605127df46beecba82ae646b7000dde5c9d374969eb68243b54"),
    "0008BBF8": ("2350239f49dad5e32eff33bc734a5d0ad862931a07695fc20cb95fbd4cd9dcc1",
                 "b69ecfb4e16eba732172b34e32844e4641e71cbcd037bf6be632001f1b28b12a"),
}


def replace_one(body, original, replacement):
    if body.count(original) != 1:
        raise ValueError(f"Expected one {original.strip()!r}")
    return body.replace(original, replacement)


def patch_setter(body):
    keep_y = locals_form(KEEP_Y, body)
    body = replace_one(body, SKIP, KEEP_SKIP)
    call = re.search(r"^        ctx->lr = 0x0007F884;.*\n", body, re.M).end()
    return replace_one(body[:call] + keep_y + body[call:], SETTER, KEEP_SETTER) + WRAPPER


def patch_hold(body):
    add, save, call = (locals_form(text, body) for text in (ADD, SAVE, KEEP_CALL))
    body = replace_one(body, HOLD, HOLD + STEP)
    body = replace_one(body, add, save + add)
    return replace_one(body, CALL, call)


def guard_hold(body):
    hold = patch_hold(body)
    save = locals_form(SAVE, body)
    hold = replace_one(hold, STEP, macos_only(STEP))
    hold = replace_one(hold, save, macos_only(save))
    retail = re.search(rf"^.*{re.escape(CALL)}.*\n", body, re.M)[0]
    call = locals_form(KEEP_CALL, body)
    return replace_one(hold, retail.replace(CALL, call), macos_only(retail.replace(CALL, call), retail))


def restore(source):
    """Undo an earlier run, in either lift form, so patching starts from the reviewed lift."""
    if RETAIL + SETTER in source:
        start = source.index(RETAIL + SETTER) + len(RETAIL)
        retail = find_function(source[start:], "0007F734")[0]
        source = source.replace(macos_only(patch_setter(retail), retail), retail)
        match = find_function(source, "0008BBF8")
        hold = match[0]
        call = locals_form(KEEP_CALL, hold)
        retail = re.search(rf"^{RETAIL}([^\n]*{re.escape(CALL)}[^\n]*\n){END_GUARD}", hold, re.M)[1]
        hold = hold.replace(macos_only(retail.replace(CALL, call), retail), retail)
        for text in (STEP, locals_form(SAVE, hold)):
            hold = hold.replace(macos_only(text), "")
        source = source[:match.start()] + hold + source[match.end():]
    source = source.replace(INCLUDE, "").replace(LEGACY_INCLUDE, "").replace(WRAPPER, "").replace(KEEP_SETTER, SETTER)
    for original, replacement in ((SKIP, KEEP_SKIP), ("", KEEP_Y), ("", STEP), ("", SAVE), (CALL, KEEP_CALL)):
        for text in (replacement, re.sub(r"ctx->([gf])pr\[(\d+)\]", lambda m: "rf"[m[1] == "f"] + m[2], replacement)):
            source = source.replace(text, original)
    return source


def patch(source):
    source = restore(source)
    for address, edit in (("0007F734", patch_setter), ("0008BBF8", guard_hold)):
        match = find_function(source, address)
        if hashlib.sha256(match[0].encode()).hexdigest() not in DIGESTS[address]:
            raise ValueError(f"func_{address} changed; review its grid hold")
        replacement = edit(match[0])
        if address == "0007F734":
            replacement = INCLUDE + macos_only(replacement, match[0])
        source = source[:match.start()] + replacement + source[match.end():]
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
