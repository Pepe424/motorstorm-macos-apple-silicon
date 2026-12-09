/* Native fast path for func_00D18624, the game's AltiVec forward copy
 * (r3 = dst, r4 = src, r5 = bytes): byte stores up to 16-byte destination
 * alignment, lvx/vperm/stvx blocks, byte stores for the tail. It writes
 * exactly [dst, dst + n) and leaves r3 at dst + head + 16 * blocks.
 * Included by tools/patch_native_copy.py into the generated unit 091, after
 * ppu_recomp.h. Overlapping or wrapping ranges return 0 so the caller runs
 * the lifted body (its forward copy smears overlaps a particular way). Only
 * r3 is set; the other registers the lift touches are volatile in the ABI. */
#pragma once

static inline int ms_native_copy_00D18624(ppu_context* ctx)
{
    const uint32_t dst = (uint32_t)ctx->gpr[3];
    const uint32_t src = (uint32_t)ctx->gpr[4];
    const uint32_t n = (uint32_t)ctx->gpr[5];
    if ((uint64_t)dst + n > 0x100000000ull || (uint64_t)src + n > 0x100000000ull) return 0;
    if (n && src < dst + n && dst < src + n) return 0;
    uint32_t head = (0u - dst) & 15u;
    if (head >= n) head = n;
    if (n) {
        ps3_gpu_read_sync(src, n);
        for (uint32_t page = dst >> 12; page <= (dst + n - 1u) >> 12; ++page)
            if (__builtin_expect(ps3_gpu_dirty_pages[page], 0)) {
                ps3_gpu_sync_invalidate(dst, n);
                break;
            }
        memcpy(vm_base + dst, vm_base + src, n);
    }
    ctx->gpr[3] = (uint32_t)(dst + head + ((n - head) & ~15u));
    return 1;
}
