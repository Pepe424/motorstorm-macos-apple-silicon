#!/usr/bin/env python3
"""Exercise the frame step and menu probe patchers together."""
import hashlib
from pathlib import Path
import re
import unittest
from unittest.mock import patch as mock_patch

import patch_frame_step_scale as frame_step
import patch_menu_probe as menu_probe


HOOKS = {
    "002EF484": "motorstorm_frame_step_scale",
    "0034087C": "motorstorm_frame_step_scale",
    "0061144C": "motorstorm_frame_step_scale",
    "006118A0": "motorstorm_frame_step_scale",
    "006E58A4": "motorstorm_frame_step_scale_30",
}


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
        probed = menu_probe.patch(scaled, unit)
        self.check_hooks(probed, addresses)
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

    def test_real_units(self):
        recompiled = Path(__file__).resolve().parents[1] / "port" / "recompiled"
        units = set(frame_step.SITES) | {"056", "057", "058", "064"}
        real_addresses = set()
        for unit in sorted(units):
            with self.subTest(unit=unit):
                path = recompiled / f"ppu_recomp_{unit}.cpp"
                self.assertTrue(path.is_file(), f"Missing generated PPU unit: {path}")
                source = path.read_text()
                if unit in frame_step.SITES:
                    self.check_patches(source, unit)
                    real_addresses.update(frame_step.SITES[unit])
                else:
                    self.assertTrue(menu_probe.patch(source, unit) == source)
        self.assertEqual(real_addresses, set(HOOKS))


if __name__ == "__main__":
    unittest.main()
