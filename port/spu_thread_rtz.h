#pragma once
/* Exact SPU float helpers for a host thread whose FPCR is already
 * round-toward-zero. Ordinary singles use one NEON instruction; rare
 * extended/overflow lanes run the same exact operation at 1/4 scale, with the
 * integer SPU implementation retained for comparison. These are
 * not IEEE round-to-nearest approximations.
 *
 * Bind the rounding mode only around lifted/interpreted SPU execution
 * (see ms_spu_exec_enter). Do not leave the thread in this mode across
 * unrelated host floating-point work. */
#include "spu_helpers.h"
#if defined(__aarch64__) && defined(__ARM_NEON)

#if defined(__clang__) && defined(__aarch64__)
#define MS_SPU_WIDE_FIX_ATTR __attribute__((noinline, preserve_most))
#else
#define MS_SPU_WIDE_FIX_ATTR __attribute__((noinline))
#endif

#ifdef __cplusplus
extern "C" {
#endif
void ms_spu_exec_enter(void);
void ms_spu_exec_leave(void);
extern int ms_spu_wide_rtz;
__attribute__((noinline)) uint32x4_t ms_spu_wide_fix_vector(
    uint32x4_t result, uint32x4_t valid,
    uint32x4_t a, uint32x4_t b, uint32x4_t c, unsigned op);
MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fa(
    uint32x4_t result, uint32x4_t valid, uint32x4_t a, uint32x4_t b);
MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fm(
    uint32x4_t result, uint32x4_t valid, uint32x4_t a, uint32x4_t b);
MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fma(
    uint32x4_t result, uint32x4_t valid, uint32x4_t a, uint32x4_t b, uint32x4_t c);
MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fms(
    uint32x4_t result, uint32x4_t valid, uint32x4_t a, uint32x4_t b, uint32x4_t c);
MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fnms(
    uint32x4_t result, uint32x4_t valid, uint32x4_t a, uint32x4_t b, uint32x4_t c);
#ifdef __cplusplus
}
#endif

static __attribute__((noinline, cold)) uint32x4_t ms_thread_fix_integer(
    uint32x4_t result, uint32x4_t valid, u128 a, u128 b, u128 c, unsigned op)
{
    uint32_t r[4], ok[4];
    vst1q_u32(r, result);
    vst1q_u32(ok, valid);
    for (unsigned i = 0; i < 4; i++) if (!ok[i])
        r[i] = op == 0 ? spu__fa_lane(a._u32[i], b._u32[i]) :
               op == 1 ? spu__fm_lane(a._u32[i], b._u32[i]) :
               op == 2 ? spu__fma_lane(a._u32[i], b._u32[i], c._u32[i], 0, 0) :
               op == 3 ? spu__fma_lane(a._u32[i], b._u32[i], c._u32[i], 0, 0x80000000u) :
                         spu__fma_lane(a._u32[i], b._u32[i], c._u32[i], 0x80000000u, 0);
    return vld1q_u32(r);
}

/* Keep the fallback's arguments in NEON registers across the call. Passing
 * three u128 unions through the C ABI would shuttle them through integer
 * registers, and a second out-of-line dispatch would add another spill. */
static inline __attribute__((always_inline)) uint32x4_t ms_spu_wide_fix(
    uint32x4_t result, uint32x4_t valid, u128 a, u128 b, u128 c, unsigned op)
{
    return ms_spu_wide_fix_vector(result, valid, vld1q_u32(a._u32),
                                 vld1q_u32(b._u32), vld1q_u32(c._u32), op);
}

static inline __attribute__((always_inline)) uint32x4_t ms_thread_fix2(
    uint32x4_t result, uint32x4_t valid, u128 a, u128 b, unsigned op)
{
    if (__builtin_expect(ms_spu_wide_rtz, 1)) {
        const uint32x4_t av = vld1q_u32(a._u32), bv = vld1q_u32(b._u32);
        return op == 0 ? ms_spu_wide_fix_fa(result, valid, av, bv)
                       : ms_spu_wide_fix_fm(result, valid, av, bv);
    }
    return ms_thread_fix_integer(result, valid, a, b, a, op);
}

static inline __attribute__((always_inline)) uint32x4_t ms_thread_fix3(
    uint32x4_t result, uint32x4_t valid, u128 a, u128 b, u128 c, unsigned op)
{
    if (__builtin_expect(ms_spu_wide_rtz, 1)) {
        const uint32x4_t av = vld1q_u32(a._u32), bv = vld1q_u32(b._u32), cv = vld1q_u32(c._u32);
        return op == 2 ? ms_spu_wide_fix_fma(result, valid, av, bv, cv) :
               op == 3 ? ms_spu_wide_fix_fms(result, valid, av, bv, cv) :
                         ms_spu_wide_fix_fnms(result, valid, av, bv, cv);
    }
    return ms_thread_fix_integer(result, valid, a, b, c, op);
}

static inline __attribute__((always_inline)) uint32x4_t ms_thread_normalize(uint32x4_t x)
{
    return vandq_u32(x, vcgeq_u32(vshlq_n_u32(x, 1), vdupq_n_u32(0x01000000u)));
}

/* Exact SPU a+b (op 0), a*b (1), a*b+c (2), a*b-c (3), c-a*b (4) for the lanes
 * the ordinary path rejects: an operand of biased exponent 255 (finite on the
 * SPU, Inf/NaN to the host) or an ordinary result >= 0x7f7fffff. Other lanes
 * are unspecified. One branch-free single-precision pass at 1/4 scale under
 * FPCR=RTZ; the scale is taken off the larger factor and off the added term.
 *  - A zero factor makes the result the addend itself, selected at the end.
 *  - Otherwise the largest term has biased exponent >= 129: the least nonzero
 *    product with a 255 operand is 0x7f800000 * 0x00800000 = 4.0. Cancellation
 *    needs terms of similar size, and a product's lowest bit is at most 47
 *    below its top, so a nonzero difference keeps exponent >= 129 - 47 = 82,
 *    80 at 1/4 scale: nothing becomes subnormal. A term
 *    of exponent 1 or 2 cannot be scaled and becomes the smallest normal; only
 *    its sign and non-zeroness can reach a truncated result.
 *  - Above the SPU range the scaled result has exponent 254 or RTZ-clamps to
 *    0x7f7fffff; vqaddq_s32 then saturates it to Smax = 0x7fffffff.
 *  - A smaller factor of exponent 255 implies a larger one of 255 and a
 *    saturated product; clamping it to 0x7f7fffff keeps that and avoids NaN. */
static inline __attribute__((always_inline)) uint32x4_t ms_spu_wide_op(
    uint32x4_t a, uint32x4_t b, uint32x4_t c, unsigned op)
{
    const uint32x4_t sign = vdupq_n_u32(0x80000000u), smin = vdupq_n_u32(0x00800000u);
    const uint32x4_t quarter = vdupq_n_u32(2u << 23);
    if (op == 0) c = b;
    if (op == 3) c = veorq_u32(c, sign);
    if (op == 4) a = veorq_u32(a, sign);
    const uint32x4_t am = vbicq_u32(a, sign), bm = vbicq_u32(b, sign), cm = vbicq_u32(c, sign);
    const uint32x4_t term = vbslq_u32(sign, c, vandq_u32(vmaxq_u32(vqsubq_u32(cm, quarter), smin),
                                                      vcgeq_u32(cm, smin)));
    const uint32x4_t small = vminq_u32(am, bm), product = vcgeq_u32(small, smin);
    const uint32x4_t big = vmaxq_u32(vqsubq_u32(op == 0 ? am : vmaxq_u32(am, bm), quarter), smin);
    uint32x4_t r;
    if (op == 0) {
        r = vbslq_u32(sign, a, vandq_u32(big, vcgeq_u32(am, smin)));
        __asm__ volatile("fadd %0.4s, %0.4s, %1.4s" : "+w"(r) : "w"(term));
    } else {
        const uint32x4_t factor = vbslq_u32(sign, veorq_u32(a, b), vminq_u32(small, vdupq_n_u32(0x7f7fffffu)));
        if (op == 1) {
            __asm__ volatile("fmul %0.4s, %1.4s, %2.4s" : "=w"(r) : "w"(big), "w"(factor));
        } else {
            r = term;
            __asm__ volatile("fmla %0.4s, %1.4s, %2.4s" : "+w"(r) : "w"(big), "w"(factor));
        }
    }
    const uint32x4_t mag = vbicq_u32(r, sign);
    r = vbslq_u32(sign, r, vreinterpretq_u32_s32(vqaddq_s32(vreinterpretq_s32_u32(mag),
                                                          vreinterpretq_s32_u32(quarter))));
    if (op == 1) return vandq_u32(r, product);
    r = vandq_u32(r, vtstq_u32(mag, mag));
    return op == 0 ? r : vbslq_u32(product, r, vandq_u32(c, vcgeq_u32(cm, smin)));
}

#define MS_THREAD_BINARY(NAME, INSTRUCTION, OP) \
static inline __attribute__((always_inline)) u128 NAME(u128 a, u128 b) { \
    uint32x4_t x = vld1q_u32(a._u32), y = vld1q_u32(b._u32), r; \
    uint32x4_t valid = vcltq_u32(vmaxq_u32(vshlq_n_u32(x, 1), vshlq_n_u32(y, 1)), \
                                vdupq_n_u32(0xff000000u)); \
    x = ms_thread_normalize(x); y = ms_thread_normalize(y); \
    __asm__ volatile(INSTRUCTION " %0.4s, %1.4s, %2.4s" : "=w"(r) : "w"(x), "w"(y)); \
    valid = vandq_u32(valid, vcltq_u32(vshlq_n_u32(r, 1), vdupq_n_u32(0xfefffffeu))); \
    r = ms_thread_normalize(r); \
    if (!spu__nv_all4(valid)) r = ms_thread_fix2(r, valid, a, b, OP); \
    return spu__nv_u128(r); \
}
MS_THREAD_BINARY(ms_thread_fa, "fadd", 0)
MS_THREAD_BINARY(ms_thread_fm, "fmul", 1)
#undef MS_THREAD_BINARY

static inline __attribute__((always_inline)) u128 ms_thread_fs(u128 a, u128 b)
{
    return ms_thread_fa(a, spu__nv_u128(veorq_u32(vld1q_u32(b._u32), vdupq_n_u32(0x80000000u))));
}

#define MS_THREAD_MADD(NAME, NP, NC, OP) \
static inline __attribute__((always_inline)) u128 NAME(u128 a, u128 b, u128 c) { \
    uint32x4_t x = vld1q_u32(a._u32), y = vld1q_u32(b._u32), r = vld1q_u32(c._u32); \
    uint32x4_t mag = vmaxq_u32(vmaxq_u32(vshlq_n_u32(x, 1), vshlq_n_u32(y, 1)), vshlq_n_u32(r, 1)); \
    uint32x4_t valid = vcltq_u32(mag, vdupq_n_u32(0xff000000u)); \
    x = veorq_u32(ms_thread_normalize(x), vdupq_n_u32(NP)); \
    y = ms_thread_normalize(y); \
    r = veorq_u32(ms_thread_normalize(r), vdupq_n_u32(NC)); \
    __asm__ volatile("fmla %0.4s, %1.4s, %2.4s" : "+w"(r) : "w"(x), "w"(y)); \
    valid = vandq_u32(valid, vcltq_u32(vshlq_n_u32(r, 1), vdupq_n_u32(0xfefffffeu))); \
    r = ms_thread_normalize(r); \
    if (!spu__nv_all4(valid)) r = ms_thread_fix3(r, valid, a, b, c, OP); \
    return spu__nv_u128(r); \
}
MS_THREAD_MADD(ms_thread_fma, 0, 0, 2)
MS_THREAD_MADD(ms_thread_fms, 0, 0x80000000u, 3)
MS_THREAD_MADD(ms_thread_fnms, 0x80000000u, 0, 4)
#undef MS_THREAD_MADD

/* Same 33-bit fixed-point interpolation as spu_fi, in two NEON u64 pairs. */
static inline __attribute__((always_inline)) uint32x2_t ms_thread_fi_pair(uint32x2_t a, uint32x2_t b)
{
    uint32x2_t exponent = vand_u32(vshr_n_u32(b, 23), vdup_n_u32(255));
    uint32x2_t base = vorr_u32(vand_u32(vshr_n_u32(b, 10), vdup_n_u32(0x1fff)), vdup_n_u32(0x2000));
    uint64x2_t magnitude = vsubq_u64(vshlq_n_u64(vmovl_u32(base), 19),
        vmull_u32(vand_u32(b, vdup_n_u32(0x3ff)), vand_u32(a, vdup_n_u32(0x7ffff))));
    uint64x2_t shift = vandq_u64(vcltq_u64(magnitude, vdupq_n_u64(1ull << 32)), vdupq_n_u64(1));
    magnitude = vshlq_u64(magnitude, vreinterpretq_s64_u64(shift));
    uint32x2_t adjusted = vsub_u32(exponent, vmovn_u64(shift));
    uint32x2_t result = vorr_u32(vand_u32(b, vdup_n_u32(0x80000000u)),
        vorr_u32(vshl_n_u32(adjusted, 23), vand_u32(vmovn_u64(vshrq_n_u64(magnitude, 9)), vdup_n_u32(0x7fffff))));
    return vand_u32(result, vand_u32(vcgt_u32(exponent, vdup_n_u32(0)), vcgt_u32(adjusted, vdup_n_u32(0))));
}

static inline __attribute__((always_inline)) u128 ms_thread_fi(u128 a, u128 b)
{
    uint32x4_t x = vld1q_u32(a._u32), y = vld1q_u32(b._u32);
    return spu__nv_u128(vcombine_u32(ms_thread_fi_pair(vget_low_u32(x), vget_low_u32(y)),
                                     ms_thread_fi_pair(vget_high_u32(x), vget_high_u32(y))));
}

#if defined(MOTORSTORM_SPU_THREAD_RTZ) && !defined(MOTORSTORM_SPU_THREAD_RTZ_NO_MACROS)
#define spu_fa ms_thread_fa
#define spu_fs ms_thread_fs
#define spu_fm ms_thread_fm
#define spu_fma ms_thread_fma
#define spu_fms ms_thread_fms
#define spu_fnms ms_thread_fnms
#define spu_fi ms_thread_fi
#endif
#endif
