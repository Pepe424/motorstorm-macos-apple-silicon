#!/usr/bin/env python3
"""ppu_vperm (the PPU lifter's NEON vperm) against the lifter's former byte loop:
every index byte value in every lane, aliasing of d with a/b/c, random vectors."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
TEST = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
HELPER
static void reference(void* d, const void* a, const void* b, const void* c) {
    uint8_t tmp[16];
    for (int i = 0; i < 16; i++) { uint8_t sel = ((const uint8_t*)c)[i] & 0x1F;
        tmp[i] = (sel < 16) ? ((const uint8_t*)a)[sel] : ((const uint8_t*)b)[sel - 16]; }
    memcpy(d, tmp, 16);
}
static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint8_t next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint8_t)rng; }
int main(void) {
    unsigned cases = 0;
    for (int round = 0; round < 20000; round++) {
        uint8_t v[4][16], w[4][16];
        for (int r = 0; r < 4; r++) for (int i = 0; i < 16; i++) v[r][i] = next();
        if (round < 256) for (int i = 0; i < 16; i++) v[3][i] = (uint8_t)(round + i * 17);
        for (int alias = 0; alias < 4; alias++) {   /* d separate, d==a, d==b, d==c */
            memcpy(w, v, sizeof v);
            uint8_t* d1 = alias ? v[alias - 1] : v[3] + 0, *d2 = alias ? w[alias - 1] : w[3] + 0;
            uint8_t out1[16], out2[16];
            if (!alias) { d1 = out1; d2 = out2; }
            reference(d1, v[0], v[1], v[2 + (alias == 3)]);
            ppu_vperm(d2, w[0], w[1], w[2 + (alias == 3)]);
            if (memcmp(d1, d2, 16)) { printf("FAIL round %d alias %d\n", round, alias); return 1; }
            cases++;
        }
    }
    printf("PASS ppu_vperm: %u cases (all index bytes, aliasing)\n", cases);
    return 0;
}
'''


def main():
    os.environ.setdefault('DEVELOPER_DIR', '/Applications/Xcode.app/Contents/Developer')
    lifter = (ROOT / 'vendor/ps3recomp/tools/ppu_lifter.py').read_text()
    helper = re.search(r'#if defined\(__aarch64__\)\n#include <arm_neon.h>\n#endif\n'
                       r'static inline __attribute__\(\(always_inline\)\) void ppu_vperm.*?\n}\n', lifter, re.S)
    assert helper, 'ppu_vperm not found in the lifter header template'
    with tempfile.TemporaryDirectory(prefix='motorstorm-vperm-') as folder:
        source = Path(folder) / 'test.c'
        source.write_text(TEST.replace('HELPER', helper[0]))
        binary = Path(folder) / 'test'
        for flags in ([], ['-U__aarch64__']):   # NEON path, and the portable loop
            subprocess.run(['clang', '-O2', '-std=c11', *flags, str(source), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    main()
