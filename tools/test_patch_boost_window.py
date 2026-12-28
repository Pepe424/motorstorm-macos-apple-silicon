#!/usr/bin/env python3
"""Exercise the boost first-window (+0x450) patcher."""
import hashlib
from pathlib import Path
import unittest
from unittest.mock import patch as mock_patch

import patch_boost_window as boost
import specialize_ppu_locals as ppu_locals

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
                for source in (lifted, ppu_locals.generate_all(lifted)[0]):
                    self.check_round_trip(source, unit)

    def check_round_trip(self, source, unit):
        patched = boost.patch(source, unit)
        self.assertEqual(boost.patch(patched, unit), patched)
        self.assertEqual(boost.restore(patched, unit), source)
        declarations = f"#include <TargetConditionals.h>\n#if !TARGET_OS_IPHONE\n{boost.DECLARATIONS}#endif\n"
        self.assertIn(declarations, patched)
        legacy = patched.replace(declarations, boost.DECLARATIONS)
        for address, (_, edits) in boost.SITES[unit].items():
            body = boost.find_function(source, address)[0]
            for _, original, replacement in edits:
                original, replacement = (boost.locals_form(t, body) for t in (original, replacement))
                guard = f"#if !TARGET_OS_IPHONE\n{replacement}#else\n{original}#endif\n"
                self.assertEqual(patched.count(guard), 1)
                legacy = legacy.replace(guard, replacement)
        self.assertEqual(boost.restore(legacy, unit), source)
        self.assertEqual(boost.patch(legacy, unit), patched)

    def synthetic(self, body_lines):
        body = "void func_00000001(ppu_context* ctx) {\n" + "".join(body_lines) + "}\n"
        sites = {"999": {"00000001": ((hashlib.sha256(body.encode()).hexdigest(),), [
            ("loc_00000010", boost.DEBIT, boost.TIMED_DEBIT),
        ])}}
        return body, sites

    def test_anchor_and_hash_failures(self):
        body, sites = self.synthetic(["loc_00000010:\n", boost.DEBIT, "loc_00000020:\n"])
        with mock_patch.dict(boost.SITES, sites, clear=True):
            self.check_round_trip(body, "999")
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
