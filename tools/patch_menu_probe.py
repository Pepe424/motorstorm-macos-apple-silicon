#!/usr/bin/env python3
"""Instrument reviewed menu timing sites in an out-of-tree PPU copy."""
import argparse
import hashlib
from pathlib import Path

from patch_frame_step_scale import SITES as STEP_SITES, find_function, locals_form, macos_only, replace_step, step_lines

# Hash the unscaled probe sites in the lifted and --all PPU locals forms.
UNSCALED_SITES = {
    "051": {
        "0056C0B0": (
            "180ccbe038fb2d07fc353640480df0cae2360d9b14145fba31331e3b33dc5b84",
            "de271faee2ab2e58b14273958ee01fffb319ef05dd60e4426b6e519f8b8613ed",
        ),
    },
    "058": {
        "006F5808": (
            "4a3baf122e57557ddd20527e5a49d6ec660f30f18b5ba10499acff2f8d5d412b",
            "4634864b31a7a0662316375a0a7afdbc0430a8d24e406455ef8eb21d14193ef1",
        ),
    },
}
UNITS = sorted(STEP_SITES.keys() | UNSCALED_SITES.keys())
DECLARATIONS = (
    'extern "C" const bool motorstorm_menu_probe_enabled;\n'
    'extern "C" void motorstorm_menu_probe(uint32_t, uint32_t, uint32_t, double);\n'
)


def insert(body, anchor, before, after=""):
    anchor, before, after = (locals_form(t, body) for t in (anchor, before, after))
    if body.count(anchor) != 1:
        raise ValueError(f"Expected one menu probe anchor: {anchor.strip()}")
    return body.replace(anchor, before + anchor + after, 1)


def patch(source, unit):
    step_sites = STEP_SITES.get(unit, {})
    unscaled_sites = UNSCALED_SITES.get(unit, {})
    matches = {address: find_function(source, address) for address in (*step_sites, *unscaled_sites)}
    parts = []
    end = 0
    for index, address in enumerate(sorted(matches, key=lambda address: matches[address].start())):
        entry = f"void func_{address}(ppu_context* ctx) {{\n"
        match = matches[address]
        body = match[0]
        if address in step_sites:
            registers, digests, *label = step_sites[address]
            original, scaled = (locals_form(t, body) for t in step_lines(registers, address=address))
            guarded = macos_only(scaled, original)
            if guarded in body:
                scaled = guarded
            reviewed = replace_step(body, scaled, original, address, *label)
        else:
            digests = unscaled_sites[address]
            reviewed = body
        if hashlib.sha256(reviewed.encode()).hexdigest() not in digests:
            raise ValueError(f"func_{address} changed; review before adding menu probe")
        if address in step_sites:
            _, probed = (locals_form(t, body) for t in step_lines(
                registers,
                "            if (motorstorm_menu_probe_enabled)\n"
                f"                motorstorm_menu_probe(0x{address}, (uint32_t)ctx->gpr[3],\n"
                "                                      (uint32_t)ctx->lr, scaled_step);\n",
                address,
            ))
            if scaled == guarded:
                probed = macos_only(probed, original)
            body = replace_step(body, scaled, probed, address, *label)
        elif address == "0056C0B0":
            # Save the byte used by the branch before the guest overwrites r0.
            body = insert(body, entry, "", "    uint32_t menu_delta_flag;\n")
            body = insert(body, "        ctx->gpr[0] = vm_read8(ctx->gpr[9] + 0xCC);\n",
                          "", "        if (motorstorm_menu_probe_enabled)\n"
                              "            menu_delta_flag = (uint32_t)ctx->gpr[0];\n")
            # Line prefix: the locals form adds write-backs before the call.
            body = insert(body, "        ctx->lr = 0x0056C148; ",
                          "        if (motorstorm_menu_probe_enabled)\n"
                          "            motorstorm_menu_probe(0x0056C148, menu_delta_flag, 0, ctx->fpr[1]);\n")
        else:
            # The lifted memory helpers use the snapshot's local _mm.
            entry += "    PPU_MM_SNAP\n"
            body = insert(body, entry, "", "    if (motorstorm_menu_probe_enabled)\n"
                          "        motorstorm_menu_probe(0x006F5808, (uint32_t)ctx->lr, (uint32_t)ctx->gpr[3],\n"
                          "                              (double)(int64_t)vm_read64((uint32_t)ctx->gpr[3] + 0x10));\n")
        parts.append(source[end:match.start()])
        if index == 0:
            parts.append(DECLARATIONS)
        parts.append(body)
        end = match.end()
    parts.append(source[end:])
    return "".join(parts)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--unit", choices=UNITS, required=True)
    parser.add_argument("--input", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    patched = patch(args.input.read_text(), args.unit)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(patched)


if __name__ == "__main__":
    main()
