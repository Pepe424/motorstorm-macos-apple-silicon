#!/usr/bin/env python3
"""Run the boost first-window count (vehicle +0x450) on simulation time in out-of-tree macOS PPU sources."""
import argparse
import hashlib
from pathlib import Path

from patch_frame_step_scale import INCLUDE, find_function, locals_form, macos_only, replace_step

DECLARATIONS = (
    'extern "C" void motorstorm_boost_window_store(uint32_t vehicle, uint32_t rate_num, uint32_t rate_den);\n'
    'extern "C" int32_t motorstorm_boost_window_count(uint32_t vehicle, int32_t count, int64_t now_us);\n'
)
# Seeds compute N = trunc(seconds * (G+0x10 / G+0x18)) with r11 = G and r9 = G+0x18.
SEED_RATE = "vm_read32(ctx->gpr[11] + 0x10), (uint32_t)ctx->gpr[9]"
# 003B9758: count - 1 becomes simulation-time debits; r26 holds the clock snapshot of 003B96C0.
DEBIT = (
    "        ctx->gpr[0] = ctx->gpr[9] + (int64_t)(-1);\n"
    "        ctx->gpr[0] = (int64_t)(int32_t)ctx->gpr[0];\n"
)
TIMED_DEBIT = (
    "        ctx->gpr[0] = (int64_t)motorstorm_boost_window_count("
    "(uint32_t)ctx->gpr[31], (int32_t)ctx->gpr[9], (int64_t)vm_read64(ctx->gpr[26]));\n"
)


def store(vehicle, value, rate="0u, 0u"):
    write = f"        vm_write32(ctx->gpr[{vehicle}] + 0x450, ctx->gpr[{value}]);\n"
    return write, f"{write}        motorstorm_boost_window_store((uint32_t)ctx->gpr[{vehicle}], {rate});\n"


# Function hashes cover the original lift and the --all PPU locals form.
# Edits are (block label or None, original, replacement); every explicit guest store is covered.
SITES = {
    "041": {
        "0039B96C": ((
            "a36fc71d03ee22973ce0f4cb8cee4484ee61560ae337e02ae3f610d979766e79",
            "00a97046f2b8942fd7f27f0346710ba3b595299a17e12ad2b467e63288eb5d62",
        ), [
            (None, *store(31, 30)),  # 0039BA3C release reset
        ]),
        "0039BAF0": ((
            "280bf4b63f56f39c3e79a6d453adadd7ceb1f1c240f63fa2ca8d3a37c6723cfb",
            "a6d3a25042cfec3aa0eb6bd34766675def79f5f34d88c36bed5a4e164e06f872",
        ), [
            (None, *store(28, 31)),  # 0039BCD4 clear
            (None, *store(28, 0, SEED_RATE)),  # 0039BD2C external seed
        ]),
    },
    "042": {
        "003B9528": ((
            "91c25532a17c42a8b4c4e21261fc3d3e2a401ad8b566ae3002d5f5940289225b",
            "b771c63478654362a75cefc10e8c445bae2d5037bc6578eb876b5b95a1aba74d",
        ), [
            ("loc_003B9758", DEBIT, TIMED_DEBIT),  # 003B976C-003B9774 debit
            ("loc_003B9ED0", *store(31, 29)),  # 003B9F30 clear
            ("loc_003B9F64", *store(31, 0, SEED_RATE)),  # 003B9FA4 updater seed
        ]),
    },
}


def restore(source, unit):
    source = source.replace(INCLUDE + macos_only(DECLARATIONS), "").replace(DECLARATIONS, "")
    for address, (_, edits) in SITES[unit].items():
        match = find_function(source, address)
        body = match[0]
        for _, original, replacement in edits:
            original, replacement = (locals_form(t, body) for t in (original, replacement))
            body = body.replace(macos_only(replacement, original), original).replace(replacement, original)
        source = source[:match.start()] + body + source[match.end():]
    return source


def patch(source, unit):
    source = restore(source, unit)
    sites = SITES[unit]
    matches = {address: find_function(source, address) for address in sites}
    parts = []
    end = 0
    for address in sorted(matches, key=lambda address: matches[address].start()):
        match = matches[address]
        digests, edits = sites[address]
        body = match[0]
        edits = [(label, locals_form(original, body), locals_form(replacement, body))
                 for label, original, replacement in edits]
        if hashlib.sha256(body.encode()).hexdigest() not in digests:
            raise ValueError(f"func_{address} changed; review its +0x450 accesses")
        for label, original, replacement in edits:
            body = replace_step(body, original, macos_only(replacement, original), address, label)
        parts.append(source[end:match.start()])
        if not end:
            parts.append(INCLUDE + macos_only(DECLARATIONS))
        parts.append(body)
        end = match.end()
    parts.append(source[end:])
    return "".join(parts)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--unit", choices=SITES, required=True)
    parser.add_argument("--input", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    patched = patch(args.input.read_text(), args.unit)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(patched)


if __name__ == "__main__":
    main()
