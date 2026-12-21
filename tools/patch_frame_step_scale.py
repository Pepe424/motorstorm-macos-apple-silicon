#!/usr/bin/env python3
"""Scale the reviewed fixed increments in out-of-tree macOS PPU sources."""
import argparse
import hashlib
from pathlib import Path
import re

# Each site records (result, state, step) FPRs and complete function hashes
# for the original lift and the --all PPU locals form, plus an optional block label.
SITES = {
    "034": {
        "0021DB4C": ((0, 0, 13), (
            "e6fd7c19e155fe9b73c0364f87803afb136b404b2ffcc9e1086946de3eaa4a86",
            "9a9bd529c4205161050d3559e4ff79d8f957b8e541740730c34301ef3379210a",
        ), "loc_002239EC"),
    },
    "038": {
        "002EF484": ((0, 0, 13), (
            "8ab69a5d8009054ba586e334e027f3d4254341855d8c61bed0b84619c9c4f2f4",
            "fbd30d55f8f8e14ebf5b39dfd2c48f80ffacd93f4e6bf93df0340c71ce2e5a25",
        )),
    },
    "039": {
        "0034087C": ((13, 13, 12), (
            "4ca42c040e2d7b65bb8e0d3d720e7523e92f419c7c08c4965cd86f4394913f2a",
            "8e3dbaa13380ece392cdc4848e9802a87e8e31b20a3eb6a864786d718a902f69",
        )),
    },
    "054": {
        "0061144C": ((13, 13, 12), (
            "bdf4acab22f83bb2f8ce09978bd62c15b752065e8016a05f9da9830ba8e06302",
            "9b2727329d89f35e4ae702d12e7d1313d0ac834171009181f7675ebebde69373",
        )),
        "006118A0": ((0, 0, 13), (
            "cb236197476b4b850afc9628cedafd57bb6ef06e00e27b2c9956ce99cc7f8bea",
            "cb6920223586e3acc9f72a3bc6546dc060af0a270747ed907af3e46993ce7ab2",
        )),
    },
    "058": {
        "006E58A4": ((0, 13, 0), (
            "a885db249dae83252358b4c7cfb48bb0c50cd6f171ff0fbc3d19163b60063963",
            "77b31789897d91b53d09f4d6d515029e5265b9e4c6a91fce6ffa49aa4c8d6903",
        )),
    },
}


def scale_hook(address):
    # The flyby and race slew use a 1/30 s step. The other sites use 1/60 s.
    return "motorstorm_frame_step_scale_30" if address in ("006E58A4", "0021DB4C") else "motorstorm_frame_step_scale"


def find_function(source, address):
    entry = f"void func_{address}(ppu_context* ctx) {{\n"
    matches = list(re.finditer(rf"^{re.escape(entry)}[\s\S]*?^\}}\n", source, re.M))
    if len(matches) != 1:
        raise ValueError(f"Expected one func_{address}")
    return matches[0]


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


def patch(source, unit):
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
        original, scaled = step_lines(registers, address=address)
        parts.append(source[end:match.start()])
        hook = scale_hook(address)
        if hook not in declared:
            parts.append(f'extern "C" float {hook}(void);\n')
            declared.add(hook)
        parts.append(replace_step(body, original, scaled, address, *label))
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
