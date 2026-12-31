#pragma once
/* Native ARM64 NEON fast path for MotorStorm WWS skeletal hierarchy forward
 * kinematics (jobmod_aeb1309d94e0_e1540, functions 0x4CC4 / 0x4BE0).
 *
 * macOS-only, guarded by !TARGET_OS_IPHONE && __aarch64__ && __ARM_NEON.
 * Runs only when FPCR is already in hardware RTZ mode, no interrupts or
 * pending transfers are active, and loop-invariant shuffle masks match 0x4B98.
 * Hot path uses indexed NEON fmul/fmla/fadd when every lane of the 8 matrix
 * quadwords is below 2^30 in magnitude. The loop runs with FPCR.FZ set, which
 * is the SPU rule: a subnormal operand counts as zero and a result below 2^-126
 * becomes zero. Sums stay below 2^62, so nothing overflows, and +0
 * canonicalization removes the only other difference. Real skeletons need the
 * small values: 31% of child bones hold rotation noise below 2^-30 (#51).
 * Other bones fall back per-bone to exact spu_fm/spu_fma/spu_fa so the entire
 * loop completes with 100% bit-exact LS, GPR, PC, trampoline, and step parity.
 * MOTORSTORM_SPU_4BE0_FZ=0 restores the older {+0} U [2^-30, 2^30) range, where
 * no intermediate is subnormal and FPCR is left alone. */

#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON)

#include "spu_thread_rtz.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static inline int ms_e1540_4be0_enabled(void)
{
#ifdef MOTORSTORM_SPU_4BE0_TEST
    extern int ms_e1540_4be0_test_enabled;
    return ms_e1540_4be0_test_enabled;
#else
    static atomic_int cached = -1;
    int value = atomic_load_explicit(&cached, memory_order_relaxed);
    if (__builtin_expect(value < 0, 0)) {
        const char* s = getenv("MOTORSTORM_SPU_4BE0_NATIVE");
        value = (s && strcmp(s, "0") == 0) ? 0 : 1;
        if (getenv("SPU_PCHIST") || getenv("SPU_HOST_DEPTH_MAX")) value = 0;
        atomic_store_explicit(&cached, value, memory_order_relaxed);
    }
    return value;
#endif
}

static inline int ms_e1540_4be0_fz(void)
{
#ifdef MOTORSTORM_SPU_4BE0_TEST
    extern int ms_e1540_4be0_test_fz;
    return ms_e1540_4be0_test_fz;
#else
    static atomic_int cached = -1;
    int value = atomic_load_explicit(&cached, memory_order_relaxed);
    if (__builtin_expect(value < 0, 0)) {
        const char* s = getenv("MOTORSTORM_SPU_4BE0_FZ");
        value = !(s && strcmp(s, "0") == 0);
        atomic_store_explicit(&cached, value, memory_order_relaxed);
    }
    return value;
#endif
}

static inline __attribute__((always_inline)) uint32x4_t ms_e1540_ls_load(const uint8_t* ls, uint32_t addr)
{
    return vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(ls + (addr & 0x3FFF0u))));
}

static inline __attribute__((always_inline)) void ms_e1540_ls_store(uint8_t* ls, uint32_t addr, uint32x4_t v)
{
    vst1q_u8(ls + (addr & 0x3FFF0u), vrev32q_u8(vreinterpretq_u8_u32(v)));
}

static inline __attribute__((always_inline)) uint32_t ms_e1540_ls_word(const uint8_t* ls, uint32_t addr)
{
    uint32_t v;
    memcpy(&v, ls + (addr & 0x3FFFCu), 4);
    return SPU_BSWAP32(v);
}

static inline __attribute__((always_inline)) uint32x4_t ms_e1540_canon_zero(uint32x4_t v)
{
    return vandq_u32(v, vcgtq_u32(vshlq_n_u32(v, 1), vdupq_n_u32(0)));
}

/* Accept +0 or normal singles in [2^-30, 2^30). Products stay in [2^-60, 2^60),
 * FMAs and final sum stay below 2^62 on a 2^-106 lattice (no overflow or
 * subnormal intermediates). */
static inline __attribute__((always_inline)) uint32x4_t ms_e1540_range_mask(uint32x4_t v)
{
    const uint32x4_t mag = vandq_u32(v, vdupq_n_u32(0x7fffffffu));
    const uint32x4_t off = vsubq_u32(mag, vdupq_n_u32(0x30800000u));
    return vorrq_u32(vceqzq_u32(v), vcltq_u32(off, vdupq_n_u32(0x1e000000u)));
}

static inline __attribute__((always_inline)) uint32x4_t ms_e1540_max2(uint32x4_t a, uint32x4_t b)
{
    return vmaxq_u32(vshlq_n_u32(a, 1), vshlq_n_u32(b, 1));
}

#define MS_E1540_FMUL_LANE(r, p, l, idx) \
    __asm__ volatile("fmul %0.4s, %1.4s, %2.s[" #idx "]" : "=w"(r) : "w"(p), "w"(l))
#define MS_E1540_FMLA_LANE(acc, p, l, idx) \
    __asm__ volatile("fmla %0.4s, %1.4s, %2.s[" #idx "]" : "+w"(acc) : "w"(p), "w"(l))
#define MS_E1540_FADD(r, a, b) \
    __asm__ volatile("fadd %0.4s, %1.4s, %2.4s" : "=w"(r) : "w"(a), "w"(b))

static __attribute__((noinline, cold)) void ms_e1540_write_child_scratch_fast(
    spu_context* ctx,
    uint32x4_t l0, uint32x4_t l1, uint32x4_t l2, uint32x4_t l3,
    uint32x4_t p0, uint32x4_t p1, uint32x4_t p3,
    uint32x4_t w0, uint32x4_t w1, uint32x4_t w2)
{
    uint32x4_t a0, a1, a2, a3, b0, b1, b2, b3, d0, d1, d2, d3;
    MS_E1540_FMUL_LANE(a0, p0, l0, 0);
    MS_E1540_FMUL_LANE(a1, p0, l1, 0);
    MS_E1540_FMUL_LANE(a2, p0, l2, 0);
    MS_E1540_FMUL_LANE(a3, p0, l3, 0);
    MS_E1540_FMUL_LANE(b0, p1, l0, 1);
    MS_E1540_FMUL_LANE(b1, p1, l1, 1);
    MS_E1540_FMUL_LANE(b2, p1, l2, 1);
    MS_E1540_FMUL_LANE(b3, p1, l3, 1);
    d0 = b0; MS_E1540_FMLA_LANE(d0, p3, l0, 3);
    d1 = b1; MS_E1540_FMLA_LANE(d1, p3, l1, 3);
    d2 = b2; MS_E1540_FMLA_LANE(d2, p3, l2, 3);
    d3 = b3; MS_E1540_FMLA_LANE(d3, p3, l3, 3);

    ctx->gpr[3]  = spu__nv_u128(w0);
    ctx->gpr[4]  = spu__nv_u128(w1);
    ctx->gpr[5]  = spu__nv_u128(w2);
    ctx->gpr[6]  = spu__nv_u128(vdupq_laneq_u32(l3, 2));
    ctx->gpr[7]  = spu__nv_u128(ms_e1540_canon_zero(d3));
    ctx->gpr[8]  = spu__nv_u128(ms_e1540_canon_zero(d1));
    ctx->gpr[9]  = spu__nv_u128(ms_e1540_canon_zero(d2));
    ctx->gpr[10] = spu__nv_u128(ms_e1540_canon_zero(b3));
    ctx->gpr[11] = spu__nv_u128(ms_e1540_canon_zero(d0));
    ctx->gpr[12] = spu__nv_u128(ms_e1540_canon_zero(b2));
    ctx->gpr[13] = spu__nv_u128(ms_e1540_canon_zero(a3));
    ctx->gpr[14] = spu__nv_u128(ms_e1540_canon_zero(b0));
    ctx->gpr[15] = spu__nv_u128(ms_e1540_canon_zero(b1));
    ctx->gpr[16] = spu__nv_u128(ms_e1540_canon_zero(a2));
    ctx->gpr[17] = spu__nv_u128(vdupq_laneq_u32(l3, 3));
    ctx->gpr[18] = spu__nv_u128(ms_e1540_canon_zero(a1));
    ctx->gpr[19] = spu__nv_u128(ms_e1540_canon_zero(a0));
}

static __attribute__((noinline, cold)) void ms_e1540_child_exact(
    spu_context* ctx, uint32_t dst_u,
    uint32x4_t l0v, uint32x4_t l1v, uint32x4_t l2v, uint32x4_t l3v,
    uint32x4_t p0v, uint32x4_t p1v, uint32x4_t p2v, uint32x4_t p3v,
    uint32_t par_next_u, uint32_t idx_next_u, int is_last)
{
#ifdef MOTORSTORM_SPU_4BE0_TEST
    extern unsigned ms_e1540_4be0_test_exact;
    ++ms_e1540_4be0_test_exact;
#endif
    const u128 p0 = spu__nv_u128(p0v), p1 = spu__nv_u128(p1v);
    const u128 p2 = spu__nv_u128(p2v), p3 = spu__nv_u128(p3v);

    const u128 a0 = spu_fm(p0, spu__nv_u128(vdupq_laneq_u32(l0v, 0)));
    const u128 b0 = spu_fm(p1, spu__nv_u128(vdupq_laneq_u32(l0v, 1)));
    const u128 c0 = spu_fma(p2, spu__nv_u128(vdupq_laneq_u32(l0v, 2)), a0);
    const u128 d0 = spu_fma(p3, spu__nv_u128(vdupq_laneq_u32(l0v, 3)), b0);
    const u128 w0 = spu_fa(c0, d0);

    const u128 a1 = spu_fm(p0, spu__nv_u128(vdupq_laneq_u32(l1v, 0)));
    const u128 b1 = spu_fm(p1, spu__nv_u128(vdupq_laneq_u32(l1v, 1)));
    const u128 c1 = spu_fma(p2, spu__nv_u128(vdupq_laneq_u32(l1v, 2)), a1);
    const u128 d1 = spu_fma(p3, spu__nv_u128(vdupq_laneq_u32(l1v, 3)), b1);
    const u128 w1 = spu_fa(c1, d1);

    const u128 a2 = spu_fm(p0, spu__nv_u128(vdupq_laneq_u32(l2v, 0)));
    const u128 b2 = spu_fm(p1, spu__nv_u128(vdupq_laneq_u32(l2v, 1)));
    const u128 c2 = spu_fma(p2, spu__nv_u128(vdupq_laneq_u32(l2v, 2)), a2);
    const u128 d2 = spu_fma(p3, spu__nv_u128(vdupq_laneq_u32(l2v, 3)), b2);
    const u128 w2 = spu_fa(c2, d2);

    const u128 a3 = spu_fm(p0, spu__nv_u128(vdupq_laneq_u32(l3v, 0)));
    const u128 b3 = spu_fm(p1, spu__nv_u128(vdupq_laneq_u32(l3v, 1)));
    const u128 l3z = spu__nv_u128(vdupq_laneq_u32(l3v, 2));
    const u128 l3w = spu__nv_u128(vdupq_laneq_u32(l3v, 3));
    const u128 c3 = spu_fma(p2, l3z, a3);
    const u128 d3 = spu_fma(p3, l3w, b3);
    const u128 w3 = spu_fa(c3, d3);

    uint8_t* const ls = ctx->ls;
    ms_e1540_ls_store(ls, dst_u, vld1q_u32(w0._u32));
    ms_e1540_ls_store(ls, dst_u + 0x10u, vld1q_u32(w1._u32));
    ms_e1540_ls_store(ls, dst_u + 0x20u, vld1q_u32(w2._u32));
    ms_e1540_ls_store(ls, dst_u + 0x30u, vld1q_u32(w3._u32));

    if (is_last || ms_e1540_ls_word(ls, par_next_u) == idx_next_u) {
        ctx->gpr[3]  = w0;
        ctx->gpr[4]  = w1;
        ctx->gpr[5]  = w2;
        ctx->gpr[6]  = l3z;
        ctx->gpr[7]  = d3;
        ctx->gpr[8]  = d1;
        ctx->gpr[9]  = d2;
        ctx->gpr[10] = b3;
        ctx->gpr[11] = d0;
        ctx->gpr[12] = b2;
        ctx->gpr[13] = a3;
        ctx->gpr[14] = b0;
        ctx->gpr[15] = b1;
        ctx->gpr[16] = a2;
        ctx->gpr[17] = l3w;
        ctx->gpr[18] = a1;
        ctx->gpr[19] = a0;
    }
}

/* Executes the full 0x4CC4 / 0x4BE0 skeletal hierarchy loop until
 * gpr[25]._u32[0] == gpr[31]._u32[0]. Returns 1 when complete (caller
 * transitions to 0x4D28), or 0 to fall back to the lifted 0x4CC4 body. */
static inline int ms_e1540_4cc4_native(spu_context* ctx)
{
#if SPU_LS_DIAGNOSTICS
    (void)ctx;
    return 0;
#else
    uint64_t mode;
    __asm__ volatile("mrs %0, fpcr" : "=r"(mode));
    if (__builtin_expect(
            !ctx->policy_mode || g_spu_trampoline_fn || !spu_hop_release_ok(ctx) ||
            (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
            (mode & 0xc00000ull) != 0xc00000ull || (mode & 0x9f02ull) != 0, 0))
        return 0;

    uint32_t par_u = ctx->gpr[23]._u32[0];
    uint32_t idx_u = ctx->gpr[25]._u32[0];
    const uint32_t count = ctx->gpr[31]._u32[0] - idx_u;
    if (__builtin_expect((par_u & 3u) != 0u || count == 0u || count > 4096u, 0))
        return 0;

    /* Verify 0x4B98 splat shuffle constants in gpr[26..29]. */
    const uint32x4_t m_ok = vandq_u32(
        vandq_u32(vceqq_u32(vld1q_u32(ctx->gpr[29]._u32), vdupq_n_u32(0x00010203u)),
                  vceqq_u32(vld1q_u32(ctx->gpr[28]._u32), vdupq_n_u32(0x04050607u))),
        vandq_u32(vceqq_u32(vld1q_u32(ctx->gpr[27]._u32), vdupq_n_u32(0x08090A0Bu)),
                  vceqq_u32(vld1q_u32(ctx->gpr[26]._u32), vdupq_n_u32(0x0C0D0E0Fu))));
    if (__builtin_expect(vminvq_u32(m_ok) == 0u, 0))
        return 0;

    uint8_t* const ls = ctx->ls;
    const uint32_t dst_base_u = ctx->gpr[32]._u32[0];
    uint32_t dst_u = ctx->gpr[20]._u32[0];
    uint32_t src_u = ctx->gpr[21]._u32[0];
    uint32_t rtr_u = ctx->gpr[24]._u32[0];
    const uint32x4_t r38_v = vld1q_u32(ctx->gpr[38]._u32);
    const u128 r39 = ctx->gpr[39];
    const u128 r40 = ctx->gpr[40];

    uint32_t child_count = 0;
    uint32_t last_is_child = 0;
    const int fz = ms_e1540_4be0_fz();
    if (fz) __asm__ volatile("msr fpcr, %0" :: "r"(mode | (1ull << 24)));

    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t parent_idx = ms_e1540_ls_word(ls, par_u);
        const int is_last = (i + 1u == count);
        if (__builtin_expect(parent_idx != idx_u, 1)) {
            /* Child bone (0x4BE0): W = L * P. */
            ++child_count;
            last_is_child = 1;
            const uint32_t p_addr = dst_base_u + (parent_idx << 6);

            const uint32x4_t l0 = ms_e1540_ls_load(ls, src_u);
            const uint32x4_t l1 = ms_e1540_ls_load(ls, src_u + 0x10u);
            const uint32x4_t l2 = ms_e1540_ls_load(ls, src_u + 0x20u);
            const uint32x4_t l3 = ms_e1540_ls_load(ls, src_u + 0x30u);

            const uint32x4_t p0 = ms_e1540_ls_load(ls, p_addr);
            const uint32x4_t p1 = ms_e1540_ls_load(ls, p_addr + 0x10u);
            const uint32x4_t p2 = ms_e1540_ls_load(ls, p_addr + 0x20u);
            const uint32x4_t p3 = ms_e1540_ls_load(ls, p_addr + 0x30u);

            int ok;
            if (__builtin_expect(fz, 1)) {
                ok = vmaxvq_u32(vmaxq_u32(vmaxq_u32(ms_e1540_max2(l0, l1), ms_e1540_max2(l2, l3)),
                                          vmaxq_u32(ms_e1540_max2(p0, p1), ms_e1540_max2(p2, p3))))
                     < 0x4e800000u << 1;
            } else {
                const uint32x4_t ok_l = vandq_u32(
                    vandq_u32(ms_e1540_range_mask(l0), ms_e1540_range_mask(l1)),
                    vandq_u32(ms_e1540_range_mask(l2), ms_e1540_range_mask(l3)));
                const uint32x4_t ok_p = vandq_u32(
                    vandq_u32(ms_e1540_range_mask(p0), ms_e1540_range_mask(p1)),
                    vandq_u32(ms_e1540_range_mask(p2), ms_e1540_range_mask(p3)));
                ok = vminvq_u32(vandq_u32(ok_l, ok_p)) != 0u;
            }

            if (__builtin_expect(ok, 1)) {
                uint32x4_t a0, b0, a1, b1, a2, b2, a3, b3, w0, w1, w2, w3;

                MS_E1540_FMUL_LANE(a0, p0, l0, 0);
                MS_E1540_FMUL_LANE(b0, p1, l0, 1);
                MS_E1540_FMUL_LANE(a1, p0, l1, 0);
                MS_E1540_FMUL_LANE(b1, p1, l1, 1);
                MS_E1540_FMLA_LANE(a0, p2, l0, 2);
                MS_E1540_FMLA_LANE(b0, p3, l0, 3);
                MS_E1540_FMLA_LANE(a1, p2, l1, 2);
                MS_E1540_FMLA_LANE(b1, p3, l1, 3);
                MS_E1540_FADD(w0, a0, b0);
                MS_E1540_FADD(w1, a1, b1);

                MS_E1540_FMUL_LANE(a2, p0, l2, 0);
                MS_E1540_FMUL_LANE(b2, p1, l2, 1);
                MS_E1540_FMUL_LANE(a3, p0, l3, 0);
                MS_E1540_FMUL_LANE(b3, p1, l3, 1);
                MS_E1540_FMLA_LANE(a2, p2, l2, 2);
                MS_E1540_FMLA_LANE(b2, p3, l2, 3);
                MS_E1540_FMLA_LANE(a3, p2, l3, 2);
                MS_E1540_FMLA_LANE(b3, p3, l3, 3);
                MS_E1540_FADD(w2, a2, b2);
                MS_E1540_FADD(w3, a3, b3);

                w0 = ms_e1540_canon_zero(w0);
                w1 = ms_e1540_canon_zero(w1);
                w2 = ms_e1540_canon_zero(w2);
                w3 = ms_e1540_canon_zero(w3);

                ms_e1540_ls_store(ls, dst_u, w0);
                ms_e1540_ls_store(ls, dst_u + 0x10u, w1);
                ms_e1540_ls_store(ls, dst_u + 0x20u, w2);
                ms_e1540_ls_store(ls, dst_u + 0x30u, w3);

                if (__builtin_expect(is_last || ms_e1540_ls_word(ls, par_u + 4u) == idx_u + 1u, 0)) {
                    ms_e1540_write_child_scratch_fast(ctx, l0, l1, l2, l3, p0, p1, p3, w0, w1, w2);
                }
            } else {
                ms_e1540_child_exact(ctx, dst_u, l0, l1, l2, l3, p0, p1, p2, p3,
                                     par_u + 4u, idx_u + 1u, is_last);
            }
        } else {
            /* Root bone (0x4CC4): preserve exact load/store order for aliasing safety. */
            last_is_child = 0;
            uint32x4_t par_q = vdupq_n_u32(0);
            if (__builtin_expect(is_last, 0)) {
                par_q = ms_e1540_ls_load(ls, par_u);
            }
            const u128 l3 = spu__nv_u128(ms_e1540_ls_load(ls, src_u + 0x30u));
            const u128 rtr_val = spu_shufb(r39, l3, r40);
            ms_e1540_ls_store(ls, rtr_u, vld1q_u32(rtr_val._u32));
            const uint32x4_t l0 = ms_e1540_ls_load(ls, src_u);
            ms_e1540_ls_store(ls, dst_u, l0);
            const uint32x4_t l1 = ms_e1540_ls_load(ls, src_u + 0x10u);
            ms_e1540_ls_store(ls, dst_u + 0x10u, l1);
            const uint32x4_t l2 = ms_e1540_ls_load(ls, src_u + 0x20u);
            ms_e1540_ls_store(ls, dst_u + 0x30u, r38_v);
            ms_e1540_ls_store(ls, dst_u + 0x20u, l2);
            if (__builtin_expect(is_last, 0)) {
                ctx->gpr[3] = spu__nv_u128(l2);
                ctx->gpr[7] = spu_shli(spu_rotqby(spu__nv_u128(par_q), spu_make_preferred_u32(par_u)), 6);
            }
        }
        ++idx_u;
        par_u += 4u;
        rtr_u += 16u;
        src_u += 64u;
        dst_u += 64u;
    }
    if (fz) __asm__ volatile("msr fpcr, %0" :: "r"(mode));

    ctx->gpr[20] = spu__nv_u128(vaddq_u32(vld1q_u32(ctx->gpr[20]._u32), vdupq_n_u32(count * 64u)));
    ctx->gpr[21] = spu__nv_u128(vaddq_u32(vld1q_u32(ctx->gpr[21]._u32), vdupq_n_u32(count * 64u)));
    ctx->gpr[23] = spu__nv_u128(vaddq_u32(vld1q_u32(ctx->gpr[23]._u32), vdupq_n_u32(count * 4u)));
    ctx->gpr[24] = spu__nv_u128(vaddq_u32(vld1q_u32(ctx->gpr[24]._u32), vdupq_n_u32(count * 16u)));
    ctx->gpr[25] = spu__nv_u128(vaddq_u32(vld1q_u32(ctx->gpr[25]._u32), vdupq_n_u32(count)));
    ctx->gpr[2]  = spu_ceq(ctx->gpr[31], ctx->gpr[25]);
    const uint64_t elided = (uint64_t)child_count * 2u - (uint64_t)last_is_child;
    ctx->steps += elided;
    if (elided > 0u) {
        const unsigned base_n = g_spu_pch_n;
        const uint64_t start = (elided > 8u) ? (elided - 8u) : 0u;
        for (uint64_t t = start; t < elided; ++t) {
            g_spu_pch[(base_n + (unsigned)t) & 7u] = (t & 1u) ? 0x4CC4u : 0x4BE0u;
        }
        g_spu_pch_n = base_n + (unsigned)elided;
    }
    return 1;
#endif
}

#undef MS_E1540_FMUL_LANE
#undef MS_E1540_FMLA_LANE
#undef MS_E1540_FADD

#endif
