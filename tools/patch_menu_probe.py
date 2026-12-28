#!/usr/bin/env python3
"""Instrument reviewed menu timing sites in an out-of-tree PPU copy."""
import argparse
import hashlib
from pathlib import Path

from patch_frame_step_scale import (
    INCLUDE,
    SITES as STEP_SITES,
    find_function,
    locals_form,
    macos_only,
    replace_step,
    step_lines,
)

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
FLAG_DECL = "    uint32_t menu_delta_flag;\n"
FLAG_SAVE = (
    "        if (motorstorm_menu_probe_enabled)\n"
    "            menu_delta_flag = (uint32_t)ctx->gpr[0];\n"
)
FLAG_PROBE = (
    "        if (motorstorm_menu_probe_enabled)\n"
    "            motorstorm_menu_probe(0x0056C148, menu_delta_flag, 0, ctx->fpr[1]);\n"
)
CLOCK_PROBE = (
    "    if (motorstorm_menu_probe_enabled)\n"
    "        motorstorm_menu_probe(0x006F5808, (uint32_t)ctx->lr, (uint32_t)ctx->gpr[3],\n"
    "                              (double)(int64_t)vm_read64((uint32_t)ctx->gpr[3] + 0x10));\n"
)


def step_probe(address):
    return (
        "            if (motorstorm_menu_probe_enabled)\n"
        f"                motorstorm_menu_probe(0x{address}, (uint32_t)ctx->gpr[3],\n"
        "                                      (uint32_t)ctx->lr, scaled_step);\n"
    )


def insert(body, anchor, before, after=""):
    anchor, before, after = (locals_form(t, body) for t in (anchor, before, after))
    if body.count(anchor) != 1:
        raise ValueError(f"Expected one menu probe anchor: {anchor.strip()}")
    return body.replace(anchor, before + anchor + after, 1)


def restore(source, unit):
    step_sites = STEP_SITES.get(unit, {})
    unscaled_sites = UNSCALED_SITES.get(unit, {})
    if not (step_sites or unscaled_sites):
        return source
    source = (
        source.replace(INCLUDE + macos_only(DECLARATIONS), "")
        .replace(macos_only(DECLARATIONS), "")
        .replace(DECLARATIONS, "")
    )
    for address, (registers, *_) in step_sites.items():
        match = find_function(source, address)
        body = match[0]
        original, scaled = (locals_form(t, body) for t in step_lines(registers, address=address))
        _, probed = (locals_form(t, body) for t in step_lines(registers, step_probe(address), address))
        restored = body.replace(macos_only(probed, original), macos_only(scaled, original)).replace(probed, scaled)
        source = source[:match.start()] + restored + source[match.end():]
    for address in unscaled_sites:
        match = find_function(source, address)
        body = match[0]
        if address == "0056C0B0":
            for snippet in (FLAG_DECL, FLAG_SAVE, FLAG_PROBE):
                text = locals_form(snippet, body)
                body = body.replace(macos_only(text), "").replace(text, "")
        else:
            for text in (CLOCK_PROBE, locals_form(CLOCK_PROBE, body)):
                body = body.replace(macos_only(text), "").replace(text, "")
        source = source[:match.start()] + body + source[match.end():]
    return source


def patch(source, unit):
    source = restore(source, unit)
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
            _, probed = (locals_form(t, body) for t in step_lines(registers, step_probe(address), address))
            body = replace_step(body, scaled, macos_only(probed, original), address, *label)
        elif address == "0056C0B0":
            # Save the byte used by the branch before the guest overwrites r0.
            body = insert(body, entry, "", macos_only(FLAG_DECL))
            body = insert(body, "        ctx->gpr[0] = vm_read8(ctx->gpr[9] + 0xCC);\n",
                          "", macos_only(FLAG_SAVE))
            # Line prefix: the locals form adds write-backs before the call.
            body = insert(body, "        ctx->lr = 0x0056C148; ", macos_only(FLAG_PROBE))
        else:
            # The lifted memory helpers use the snapshot's local _mm; entry runs before locals.
            entry += "    PPU_MM_SNAP\n"
            if body.count(entry) != 1:
                raise ValueError(f"Expected one menu probe anchor: {entry.strip()}")
            body = body.replace(entry, entry + macos_only(CLOCK_PROBE), 1)
        parts.append(source[end:match.start()])
        if index == 0:
            parts.append(INCLUDE + macos_only(DECLARATIONS))
        parts.append(body)
        end = match.end()
    parts.append(source[end:])
    return "".join(parts)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--unit", choices=UNITS, required=True)
    parser.add_argument("--input", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--restore", action="store_true", help="Remove menu probe instrumentation")
    args = parser.parse_args()
    text = args.input.read_text()
    result = restore(text, args.unit) if args.restore else patch(text, args.unit)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(result)


if __name__ == "__main__":
    main()
