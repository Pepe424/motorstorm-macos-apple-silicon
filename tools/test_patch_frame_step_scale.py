#!/usr/bin/env python3
"""Exercise the frame step and menu probe patchers together."""
import hashlib
from pathlib import Path
import re
import unittest
from unittest.mock import patch as mock_patch

import patch_frame_step_scale as frame_step
import patch_menu_probe as menu_probe
import specialize_ppu_locals as ppu_locals


HOOKS = {
    "0021DB4C": "motorstorm_frame_step_scale_30",
    "002EF484": "motorstorm_frame_step_scale",
    "0034087C": "motorstorm_frame_step_scale",
    "0061144C": "motorstorm_frame_step_scale",
    "006118A0": "motorstorm_frame_step_scale",
    "006E58A4": "motorstorm_frame_step_scale_30",
}
RECOMPILED = Path(__file__).resolve().parents[1] / "port" / "recompiled"
REAL_UNITS = set(frame_step.SITES) | {"051", "056", "057", "058", "064"}


class FrameStepPatchTest(unittest.TestCase):
    def check_hooks(self, source, addresses):
        for hook in {HOOKS[address] for address in addresses}:
            declaration = f'extern "C" float {hook}(void);'
            self.assertEqual(source.count(declaration), 1)
            self.assertLess(source.index(declaration), source.index(f"{hook}()"))
        for address in addresses:
            body = frame_step.find_function(source, address)[0]
            self.assertEqual(
                re.findall(r"const double scaled_step = .* \* (\w+)\(\);", body),
                [HOOKS[address]],
            )

    def check_patches(self, source, unit):
        addresses = frame_step.SITES[unit]
        scaled = frame_step.patch(source, unit)
        self.check_hooks(scaled, addresses)
        self.assertEqual(frame_step.patch(scaled, unit), scaled)
        self.assertEqual(frame_step.restore(scaled, unit), source)
        legacy = scaled
        for address, (registers, *_) in addresses.items():
            body = frame_step.find_function(source, address)[0]
            original, replacement = (frame_step.locals_form(t, body)
                                     for t in frame_step.step_lines(registers, address=address))
            self.assertIn(f"#else\n{original}#endif\n", scaled)
            legacy = legacy.replace(frame_step.macos_only(replacement, original), replacement)
        for hook in {HOOKS[address] for address in addresses}:
            declaration = frame_step.declaration(hook)
            guarded = f"#include <TargetConditionals.h>\n#if !TARGET_OS_IPHONE\n{declaration}#endif\n"
            self.assertIn(guarded, scaled)
            legacy = legacy.replace(guarded, declaration)
        self.assertEqual(frame_step.restore(legacy, unit), source)
        self.assertEqual(frame_step.patch(legacy, unit), scaled)
        probed = menu_probe.patch(scaled, unit)
        self.check_hooks(probed, addresses)
        self.assertEqual(menu_probe.patch(probed, unit), probed)
        self.assertEqual(menu_probe.restore(probed, unit), scaled)
        self.assertEqual(probed.count(menu_probe.INCLUDE + menu_probe.macos_only(menu_probe.DECLARATIONS)), 1)
        self.assertEqual(probed.count(menu_probe.DECLARATIONS), 1)
        self.assertLess(probed.index(menu_probe.DECLARATIONS), probed.index("if (motorstorm_menu_probe_enabled)"))
        for address in addresses:
            self.assertIn(f"motorstorm_menu_probe(0x{address},", probed)

    def test_synthetic_units(self):
        for addresses in (("006E58A4",), ("0061144C", "006118A0"),
                          ("006118A0", "006E58A4", "0061144C")):
            with self.subTest(addresses=addresses):
                source = ""
                sites = {}
                for address in addresses:
                    body = (
                        f"void func_{address}(ppu_context* ctx) {{\n"
                        "        ctx->fpr[0] = ppu_fp_single(ppu_fadd(ctx->fpr[1], ctx->fpr[2]));\n"
                        "}\n"
                    )
                    source += body
                    sites[address] = ((0, 1, 2), (hashlib.sha256(body.encode()).hexdigest(),))

                with mock_patch.dict(frame_step.SITES, {"synthetic": dict(sorted(sites.items()))}):
                    self.check_patches(source, "synthetic")
                    mutated = source.replace(" {\n", " {\n    // Changed body.\n", 1)
                    with self.assertRaisesRegex(ValueError, "changed; review before scaling"):
                        frame_step.patch(mutated, "synthetic")
                    scaled = frame_step.patch(source, "synthetic")
                    with self.assertRaisesRegex(ValueError, "changed; review before adding menu probe"):
                        menu_probe.patch(scaled.replace(" {\n", " {\n    // Changed body.\n", 1), "synthetic")

    def check_flyby_blocks(self, source, unit):
        address = "0021DB4C"
        original = frame_step.find_function(source, address)[0]
        scaled = frame_step.patch(source, unit)
        for patched in (scaled, menu_probe.patch(scaled, unit)):
            body = frame_step.find_function(patched, address)[0]
            self.assertRegex(body, r"(?m)^loc_002239EC:\n(?:(?!^loc_)[^\n]*\n)*?"
                                  r"[^\n]*motorstorm_frame_step_scale_30\(\)")
            sibling = "loc_00223A00:\n"
            self.assertEqual(body.split(sibling, 1)[1], original.split(sibling, 1)[1])

    def test_label_scoped_step(self):
        address = "0021DB4C"
        registers = (0, 0, 13)
        original, _ = frame_step.step_lines(registers, address=address)
        source = (
            f"void func_{address}(ppu_context* ctx) {{\n"
            f"loc_002239EC:\n{original}"
            f"loc_00223A00:\n{original}"
            "}\n"
        )
        digest = hashlib.sha256(source.encode()).hexdigest()
        sites = {address: (registers, (digest,), "loc_002239EC")}
        with mock_patch.dict(frame_step.SITES, {"synthetic": sites}):
            self.check_flyby_blocks(source, "synthetic")

    def test_locals_form(self):
        body = "    uint64_t r3 = ctx->gpr[3]; double f1 = ctx->fpr[1];\n"
        self.assertEqual(frame_step.locals_form("ctx->gpr[3] ctx->fpr[1] ctx->gpr[4] ctx->fpr[13]", body),
                         "r3 f1 ctx->gpr[4] ctx->fpr[13]")
        self.assertEqual(frame_step.locals_form("ctx->gpr[3]", "uint64_t _cs_3 = ctx->gpr[3];"), "ctx->gpr[3]")

    @unittest.skipUnless(all((RECOMPILED / f"ppu_recomp_{unit}.cpp").is_file() for unit in REAL_UNITS),
                         "SKIP: no local lift")
    def test_real_units(self):
        units = REAL_UNITS - {"051"}
        real_addresses = set()
        for unit in sorted(units):
            with self.subTest(unit=unit):
                path = RECOMPILED / f"ppu_recomp_{unit}.cpp"
                self.assertTrue(path.is_file(), f"Missing generated PPU unit: {path}")
                source = path.read_text()
                if unit in frame_step.SITES:
                    converted = ppu_locals.generate_all(source)[0]  # the --all build input
                    for form in (source, converted):
                        self.check_patches(form, unit)
                        if unit == "034":
                            self.check_flyby_blocks(form, unit)
                    for address in frame_step.SITES[unit]:
                        body = frame_step.find_function(frame_step.patch(converted, unit), address)[0]
                        self.assertRegex(body, r"const double scaled_step = f\d+ \* ")
                    real_addresses.update(frame_step.SITES[unit])
                else:
                    self.assertTrue(menu_probe.patch(source, unit) == source)
        self.assertEqual(real_addresses, set(HOOKS))
        lifted = (RECOMPILED / "ppu_recomp_051.cpp").read_text()
        for source, flag in ((lifted, "ctx->gpr[0]"), (ppu_locals.generate_all(lifted)[0], "r0")):
            probed = menu_probe.patch(source, "051")
            self.assertIn(f"menu_delta_flag = (uint32_t){flag};", probed)
            self.assertEqual(probed.count("motorstorm_menu_probe(0x0056C148,"), 1)


if __name__ == "__main__":
    unittest.main(verbosity=2)  # test_runtime.sh needs the SKIP reason on stdout
