#!/usr/bin/env python3
"""Check both GroundRush hook placements against the generated game lift."""
from pathlib import Path
import unittest

if __package__:
    from .patch_detail_distance import patch
else:
    from patch_detail_distance import patch


class DetailDistanceHookTest(unittest.TestCase):
    def setUp(self):
        root = Path(__file__).resolve().parents[1]
        self.source = (root / "port/recompiled/ppu_recomp_060.cpp").read_text()

    def test_scales_after_each_read_and_preserves_every_other_instruction(self):
        hook = "        motorstorm_scale_detail_distance((uint32_t)ctx->gpr[23]);\n"
        declaration = 'extern "C" void motorstorm_scale_detail_distance(uint32_t);\n'
        patched = patch(self.source)
        self.assertEqual(patched.count(hook), 2)
        for pc in ("00736ABC", "007376DC"):
            self.assertIn(
                f"ctx->lr = 0x{pc}; ps3_indirect_call(ctx); DRAIN_TRAMPOLINE(ctx);\n"
                "        ctx->gpr[2] = vm_read64(ctx->gpr[1] + 0x28);\n" + hook,
                patched,
            )
        self.assertEqual(patched.replace(hook, "").replace(declaration, ""), self.source)

    def test_rejects_changes_to_either_lifted_reader(self):
        for pc in ("00736ABC", "007376DC"):
            with self.subTest(pc=pc), self.assertRaises(ValueError):
                patch(self.source.replace(f"ctx->lr = 0x{pc};", f"ctx->lr = 0x{pc}u;", 1))


if __name__ == "__main__":
    unittest.main()
