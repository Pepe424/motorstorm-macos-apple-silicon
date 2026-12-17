#!/usr/bin/env python3
"""Check the camera hook against the generated game lift."""
from pathlib import Path
import unittest

if __package__:
    from .patch_fov import patch
else:
    from patch_fov import patch


class FovHookTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = Path(__file__).resolve().parents[1]
        cls.source = (root / "port/recompiled/ppu_recomp_035.cpp").read_text()

    def test_inserts_after_camera_bounds_and_preserves_every_other_instruction(self):
        declaration = 'extern "C" float motorstorm_adjust_fov_deg(float);\n'
        start = "void func_0027AE30(ppu_context* ctx) {\n"
        anchor = "        if (((ctx->cr >> 2) & 1)) goto loc_0027B5F0;\n"
        hook = "        ctx->fpr[1] = motorstorm_adjust_fov_deg((float)ctx->fpr[1]);\n"
        patched = patch(self.source)
        self.assertIn(declaration + start, patched)
        self.assertEqual(patched.count(hook), 1)
        body = patched.split(start, 1)[1].split("\n}\n", 1)[0]
        self.assertIn(anchor + hook, body)
        self.assertEqual(patched.replace(hook, "").replace(declaration, ""), self.source)

    def test_rejects_modified_camera_function(self):
        start = "void func_0027AE30(ppu_context* ctx) {\n"
        with self.assertRaisesRegex(ValueError, "Camera function 0027AE30 changed"):
            patch(self.source.replace(start, start + "    /* changed lift */\n", 1))


if __name__ == "__main__":
    unittest.main()
