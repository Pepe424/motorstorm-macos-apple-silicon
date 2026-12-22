#!/usr/bin/env python3
"""Fingerprint checks for the frame-step and race-lobby hooks (patch_frame_step.py)."""
import hashlib
import unittest
from unittest.mock import patch as mock_patch

import patch_frame_step as frame_step

TIMER = (frame_step.SIGNATURE + "\n"
         "        ctx->gpr[31] = ctx->gpr[30] + (int64_t)(0x10);\n"
         "        ctx->gpr[4] = vm_read32(ctx->gpr[3] + 0x8);\n"
         + frame_step.ANCHOR +
         "        return;\n}\n")
LOBBY = (frame_step.LOBBY_SIGNATURE + "\n"
         "        ctx->gpr[9] = vm_read32(ctx->gpr[22] + 0x70);\n"
         + frame_step.LOBBY_ANCHOR +
         "        return;\n}\n")
# (name, patcher, fixture, hook, declaration, digest set, setup line, changed setup)
CASES = (
    ("timer", frame_step.patch, TIMER, frame_step.HOOK, frame_step.DECLARATION, "TIMER_DIGESTS",
     "ctx->gpr[4] = vm_read32(ctx->gpr[3] + 0x8);", "ctx->gpr[4] = ctx->gpr[5];"),
    ("lobby", frame_step.patch_lobby, LOBBY, frame_step.LOBBY_HOOK, frame_step.LOBBY_DECLARATION,
     "LOBBY_DIGESTS", "ctx->gpr[9] = vm_read32(ctx->gpr[22] + 0x70);", "ctx->gpr[9] = ctx->gpr[5];"),
)


def digest(source):
    return {hashlib.sha256(source[:source.index("\n}")].encode()).hexdigest()}


class PatchFrameStepTest(unittest.TestCase):
    def test_fingerprint(self):
        for name, fn, fixture, hook, declaration, digests, setup, changed in CASES:
            source = "// unit\n" + fixture
            with self.subTest(name), mock_patch.object(frame_step, digests, digest(fixture)):
                patched = fn(source)
                self.assertEqual(patched.count(declaration), 1)
                self.assertLess(patched.index(declaration), patched.index(fixture.split("\n")[0]))
                self.assertEqual(patched.count(hook), 1)
                self.assertEqual(fn(patched), patched)  # idempotent
                # Anchors (or hook) kept, but the register now comes from somewhere else.
                for mutated in (source.replace(setup, changed), patched.replace(setup, changed)):
                    self.assertNotIn(setup, mutated)
                    with self.assertRaisesRegex(ValueError, "changed; review"):
                        fn(mutated)
                # A doubled hook is not the audited form either.
                with self.assertRaises(ValueError):
                    fn(patched.replace(hook, hook + hook, 1))

    @unittest.skipUnless((frame_step.ROOT / "port/recompiled/ppu_recomp_058.cpp").exists(), "SKIP: no local lift")
    def test_real_lift(self):
        for unit, fn in (("058", frame_step.patch), ("044", frame_step.patch_lobby)):
            source = (frame_step.ROOT / f"port/recompiled/ppu_recomp_{unit}.cpp").read_text()
            patched = fn(source)
            self.assertEqual(fn(patched), patched)

    def test_missing_function(self):
        for name, fn, *_ in CASES:
            with self.subTest(name), self.assertRaisesRegex(ValueError, "Expected one"):
                fn("// no function\n")


if __name__ == "__main__":
    unittest.main()
