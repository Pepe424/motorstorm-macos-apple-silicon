#!/usr/bin/env python3
"""Scale the reviewed fixed increments in out-of-tree macOS PPU sources."""
import argparse
import hashlib
from pathlib import Path
import re

# Each site records (result, state, step) FPRs and complete function hashes
# for the original lift and the --all PPU locals form (registers as locals), plus
# an optional block label.
SITES = {
    "034": {
        "0021DB4C": ((0, 0, 13), (
            "e6fd7c19e155fe9b73c0364f87803afb136b404b2ffcc9e1086946de3eaa4a86",
            "5984e4f07ad812472179ee020bd425129a2b02ca294116878f52eb9001fbd1bd",
        ), "loc_002239EC"),
    },
    "038": {
        "002EF484": ((0, 0, 13), (
            "8ab69a5d8009054ba586e334e027f3d4254341855d8c61bed0b84619c9c4f2f4",
            "c8a07b7607736162b112c877eddc3916980eb7d420df32d624efd5a8e98eb5ac",
        )),
    },
    "039": {
        "0034087C": ((13, 13, 12), (
            "4ca42c040e2d7b65bb8e0d3d720e7523e92f419c7c08c4965cd86f4394913f2a",
            "0125f40c9a457f49e61a007e18523d7f43c92f939e4ff9581150b91d4cd2d86c",
        )),
    },
    "054": {
        "0061144C": ((13, 13, 12), (
            "bdf4acab22f83bb2f8ce09978bd62c15b752065e8016a05f9da9830ba8e06302",
            "e73316a42f102b5974c6bd1315712425d28f2c7e6e2eeecdf9aa0acbc6a5d4b4",
        )),
        "006118A0": ((0, 0, 13), (
            "cb236197476b4b850afc9628cedafd57bb6ef06e00e27b2c9956ce99cc7f8bea",
            "aaa84fa3dc3db6559728a6f55c933ab3c9c4c1b86c68646e2fb619e5e3f11e21",
        )),
    },
    "058": {
        "006E58A4": ((0, 13, 0), (
            "a885db249dae83252358b4c7cfb48bb0c50cd6f171ff0fbc3d19163b60063963",
            "fdce4d1005f2297e7ce96e2d3bc536db839b474ac26bff5ac55151400f50dcfe",
        )),
    },
}


INCLUDE = "#include <TargetConditionals.h>\n"
MACOS = "#if !TARGET_OS_IPHONE\n"
RETAIL = "#else\n"
END_GUARD = "#endif\n"


def macos_only(patched, retail=""):
    return MACOS + patched + (RETAIL + retail if retail else "") + END_GUARD


def declaration(hook):
    return f'extern "C" float {hook}(void);\n'


def scale_hook(address):
    # The flyby and race slew use a 1/30 s step. The other sites use 1/60 s.
    return "motorstorm_frame_step_scale_30" if address in ("006E58A4", "0021DB4C") else "motorstorm_frame_step_scale"


def find_function(source, address):
    entry = f"void func_{address}(ppu_context* ctx) {{\n"
    matches = list(re.finditer(rf"^{re.escape(entry)}[\s\S]*?^\}}\n", source, re.M))
    if len(matches) != 1:
        raise ValueError(f"Expected one func_{address}")
    return matches[0]


def locals_form(text, body):
    """Spell ctx->gpr/fpr slots as the PPU locals pass's locals where body
    declares them: inside a converted body those slots are stale between calls."""
    def spell(m):
        name = ("r" if m[1] == "gpr" else "f") + m[2]
        return name if re.search(rf"\b(?:uint64_t|double) {name} = {re.escape(m[0])};", body) else m[0]
    return re.sub(r"ctx->(gpr|fpr)\[(\d+)\]", spell, text)


def step_lines(registers, before_add="", address=""):
    result, state, step = (f"ctx->fpr[{index}]" for index in registers)
    add = f"{result} = ppu_fp_single(ppu_fadd({state}, "
    original = f"        {add}{step}));\n"
    hook = scale_hook(address)
    scaled = (
        "        {\n"
        f"            const double scaled_step = {step} * {hook}();\n"
        f"{before_add}"
        f"            {add}scaled_step));\n"
        "        }\n"
    )
    return original, scaled


def replace_step(body, original, replacement, address, label=None):
    if label is not None:
        match = re.search(rf"^{re.escape(label)}:\n", body, re.M)
        if match is None:
            raise ValueError(f"Missing {label} in func_{address}")
        start = match.start()
        next_label = re.compile(r"^loc_[0-9A-Fa-f]+:\n", re.M).search(body, match.end())
        end = next_label.start() if next_label else len(body)
    else:
        start, end = 0, len(body)

    block = body[start:end]
    if block.count(original) != 1:
        raise ValueError(f"Expected one frame step add in func_{address}")
    return body[:start] + block.replace(original, replacement, 1) + body[end:]


def restore(source, unit):
    for address, (registers, *_) in SITES[unit].items():
        hook = declaration(scale_hook(address))
        source = source.replace(INCLUDE + macos_only(hook), "").replace(hook, "")
        match = find_function(source, address)
        body = match[0]
        original, scaled = (locals_form(t, body) for t in step_lines(registers, address=address))
        restored = body.replace(macos_only(scaled, original), original).replace(scaled, original)
        source = source[:match.start()] + restored + source[match.end():]
    return source


def patch(source, unit):
    source = restore(source, unit)
    declared = set()
    sites = SITES[unit]
    matches = {address: find_function(source, address) for address in sites}
    parts = []
    end = 0
    for address in sorted(matches, key=lambda address: matches[address].start()):
        match = matches[address]
        registers, digests, *label = sites[address]
        body = match[0]
        if hashlib.sha256(body.encode()).hexdigest() not in digests:
            raise ValueError(f"func_{address} changed; review before scaling its step")
        original, scaled = (locals_form(t, body) for t in step_lines(registers, address=address))
        parts.append(source[end:match.start()])
        hook = scale_hook(address)
        if hook not in declared:
            parts.append(INCLUDE + macos_only(declaration(hook)))
            declared.add(hook)
        parts.append(replace_step(body, original, macos_only(scaled, original), address, *label))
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
