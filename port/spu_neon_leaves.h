#pragma once
#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON) && !SPU_LS_DIAGNOSTICS

#include "spu_e1cd90_neon.h"
#define MOTORSTORM_SHUFB_NEON_NO_MACRO
#include "spu_shufb_neon.h"
#undef MOTORSTORM_SHUFB_NEON_NO_MACRO

static inline int ms_spu_neon_leaves_enabled(void)
{
    static atomic_int cached = -1;
    int value = atomic_load_explicit(&cached, memory_order_relaxed);
    if (__builtin_expect(value < 0, 0)) {
        const char* s = getenv("MOTORSTORM_SPU_NEON_LEAVES");
        value = !(s && strcmp(s, "0") == 0);
        atomic_store_explicit(&cached, value, memory_order_relaxed);
    }
    return value;
}

/* The lifted loop stores once before the unsigned comparison. Finish at
 * most one LS lap here. Longer or nonterminating ranges use the lift. */
static inline int ms_spu_neon_fill(spu_context* ctx)
{
    const uint32_t first = ctx->gpr[3]._u32[0];
    const uint32_t next = first + 16;
    const uint32_t limit = ctx->gpr[4]._u32[0];
    const uint32_t extra = next < limit ? ((limit - next - 1) >> 4) + 1 : 0;
    if (extra >= SPU_LS_SIZE / 16 || extra > (UINT32_MAX - next) / 16)
        return 0;

    uint32_t addr = (first + ctx->gpr[126]._u32[0]) & (SPU_LS_MASK & ~15u);
    uint32_t left = extra + 1;
    const u128 pattern = ctx->gpr[5];
    const uint32x4_t pv = vld1q_u32(pattern._u32);
    const int zero = !vmaxvq_u32(pv);
    const uint8x16_t be = vrev32q_u8(vreinterpretq_u8_u32(pv));
    do {
        const uint32_t capacity = (SPU_LS_SIZE - addr) / 16;
        const uint32_t count = left < capacity ? left : capacity;
        const uint32_t end = addr + count * 16;
        if (zero)
            memset(ctx->ls + addr, 0, count * 16);
        else
            for (; addr < end; addr += 16) vst1q_u8(ctx->ls + addr, be);
        addr = 0;
        left -= count;
    } while (left);
    ctx->gpr[3] = spu_ai(ctx->gpr[3], 16 * (extra + 1));
    ctx->gpr[6] = spu_clgt(ctx->gpr[4], ctx->gpr[3]);
    return 1;
}

#endif
