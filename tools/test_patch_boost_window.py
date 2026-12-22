#!/usr/bin/env python3
"""Exercise the boost first-window (+0x450) patcher."""
import difflib
import hashlib
from pathlib import Path
import re
import unittest
from unittest.mock import patch as mock_patch

import patch_boost_window as boost
import specialize_ppu_locals as ppu_locals

STORE = "        motorstorm_boost_window_store((uint32_t)ctx->gpr[{}], {});\n"
EXPECTED = {
    "041": [
        STORE.format(31, "0u, 0u"),
        STORE.format(28, "0u, 0u"),
        STORE.format(28, boost.SEED_RATE),
    ],
    "042": [
        boost.TIMED_DEBIT,
        STORE.format(31, "0u, 0u"),
        STORE.format(31, boost.SEED_RATE),
    ],
}


def changes(before, after):
    diff = difflib.ndiff(before.splitlines(True), after.splitlines(True))
    return [line for line in diff if line[:1] in "+-"]


RECOMPILED = Path(__file__).resolve().parents[1] / "port" / "recompiled"


class BoostWindowPatchTest(unittest.TestCase):
    @unittest.skipUnless(all((RECOMPILED / f"ppu_recomp_{unit}.cpp").exists() for unit in boost.SITES),
                         "SKIP: no local lift")
    def test_real_units(self):
        for unit in boost.SITES:
            with self.subTest(unit=unit):
                path = RECOMPILED / f"ppu_recomp_{unit}.cpp"
                self.assertTrue(path.is_file(), f"Missing generated PPU unit: {path}")
                lifted = path.read_text()
                for source, spell in ((lifted, lambda t: t),  # and the --all locals build input
                                      (ppu_locals.generate_all(lifted)[0], lambda t: re.sub(r"ctx->gpr\[(\d+)\]", r"r\1", t))):
                    patched = boost.patch(source, unit)
                    self.assertEqual(boost.patch(patched, unit), patched)
                    added = [line[2:] for line in changes(source, patched) if line[0] == "+"]
                    removed = [line[2:] for line in changes(source, patched) if line[0] == "-"]
                    self.assertEqual(added, boost.DECLARATIONS.splitlines(True) + [spell(t) for t in EXPECTED[unit]])
                    self.assertEqual(removed, spell(boost.DEBIT).splitlines(True) if unit == "042" else [])
                    self.assertLess(patched.index(boost.DECLARATIONS), patched.index("motorstorm_boost_window_store(("))
                    # Every explicit guest store to +0x450 in the patched functions is followed by a reset,
                    # except the debit store that publishes the timed count.
                    for address in boost.SITES[unit]:
                        lines = boost.find_function(patched, address)[0].splitlines()
                        for i, line in enumerate(lines):
                            if "+ 0x450, " in line and "vm_write32" in line:
                                hooked = "motorstorm_boost_window_store" in lines[i + 1]
                                debit = "motorstorm_boost_window_count" in lines[i - 2]
                                self.assertNotEqual(hooked, debit)

    def synthetic(self, body_lines):
        body = "void func_00000001(ppu_context* ctx) {\n" + "".join(body_lines) + "}\n"
        sites = {"999": {"00000001": ((hashlib.sha256(body.encode()).hexdigest(),), [
            ("loc_00000010", boost.DEBIT, boost.TIMED_DEBIT),
        ])}}
        return body, sites

    def test_anchor_and_hash_failures(self):
        body, sites = self.synthetic(["loc_00000010:\n", boost.DEBIT, "loc_00000020:\n"])
        with mock_patch.dict(boost.SITES, sites, clear=True):
            self.assertIn(boost.TIMED_DEBIT, boost.patch(body, "999"))
            with self.assertRaisesRegex(ValueError, "changed"):
                boost.patch(body.replace("loc_00000020", "loc_00000030"), "999")
            with self.assertRaisesRegex(ValueError, "Expected one func_00000001"):
                boost.patch("", "999")
        body, sites = self.synthetic(["loc_00000011:\n", boost.DEBIT])
        with mock_patch.dict(boost.SITES, sites, clear=True):
            with self.assertRaisesRegex(ValueError, "Missing loc_00000010"):
                boost.patch(body, "999")
        body, sites = self.synthetic(["loc_00000010:\n", "loc_00000020:\n", boost.DEBIT])
        with mock_patch.dict(boost.SITES, sites, clear=True):
            with self.assertRaisesRegex(ValueError, "Expected one"):
                boost.patch(body, "999")


if __name__ == "__main__":
    unittest.main()
