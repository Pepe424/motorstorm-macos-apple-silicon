#include "spu_thread_rtz.h"
#if defined(__aarch64__) && defined(__ARM_NEON)
#include "spu_float_scope.h"

/* Launch-time A/B switch. The original integer fallback stays in the binary.
 * This is read before SPU execution, never on the arithmetic hot path. */
int ms_spu_wide_rtz = 1;
__attribute__((constructor)) static void ms_spu_wide_configure(void)
{
    const char* value = getenv("MOTORSTORM_SPU_WIDE_RTZ");
    ms_spu_wide_rtz = !value || strcmp(value, "0");
}

/* Map the SPU encoding directly into binary64. Unlike an IEEE float cast,
 * this preserves exponent 255 as finite; exponent zero is always +0.
 * Every SPU single is exactly representable in binary64. */
static inline float64x2_t ms_spu_widen(uint32x2_t input)
{
    const uint64x2_t x = vmovl_u32(input);
    const uint64x2_t mag = vandq_u64(x, vdupq_n_u64(0x7fffffffu));
    const uint64x2_t sign = vshlq_n_u64(vandq_u64(x, vdupq_n_u64(0x80000000u)), 32);
    uint64x2_t bits = vorrq_u64(sign, vaddq_u64(vshlq_n_u64(mag, 29),
                                              vdupq_n_u64(896ull << 52)));
    bits = vandq_u64(bits, vcgeq_u64(mag, vdupq_n_u64(0x00800000u)));
    return vreinterpretq_f64_u64(bits);
}

/* Truncate the significand to 24 bits, saturate the SPU extended range,
 * and flush underflow/negative zero. Do not use FCVT: exponent 255 is not
 * an IEEE single. All results here are finite binary64 values. */
static inline uint32x2_t ms_spu_narrow(float64x2_t value)
{
    const uint64x2_t bits = vreinterpretq_u64_f64(value);
    const uint64x2_t mag = vandq_u64(bits, vdupq_n_u64(0x7fffffffffffffffull));
    const uint32x2_t sign = vand_u32(vmovn_u64(vshrq_n_u64(bits, 32)),
                                   vdup_n_u32(0x80000000u));
    uint32x2_t r = vmovn_u64(vshrq_n_u64(vsubq_u64(mag, vdupq_n_u64(896ull << 52)), 29));
    r = vbsl_u32(vmovn_u64(vcgeq_u64(mag, vdupq_n_u64(1152ull << 52))),
                 vdup_n_u32(0x7fffffffu), r);
    r = vorr_u32(r, sign);
    return vand_u32(r, vmovn_u64(vcgeq_u64(mag, vdupq_n_u64(897ull << 52))));
}

static inline __attribute__((always_inline)) double ms_spu_widen1(uint32_t u)
{
    const uint32_t mag = u & 0x7fffffffu;
    if (mag < 0x00800000u) return 0.0;
    const uint64_t bits = ((uint64_t)(u & 0x80000000u) << 32) |
                          (((uint64_t)mag << 29) + (896ull << 52));
    double d;
    memcpy(&d, &bits, 8);
    return d;
}

static inline __attribute__((always_inline)) uint32_t ms_spu_narrow1(double d)
{
    uint64_t bits;
    memcpy(&bits, &d, 8);
    const uint64_t mag = bits & 0x7fffffffffffffffull;
    if (mag < (897ull << 52)) return 0u;
    const uint32_t sign = (uint32_t)(bits >> 32) & 0x80000000u;
    if (mag >= (1152ull << 52)) return sign | 0x7fffffffu;
    return sign | (uint32_t)((mag - (896ull << 52)) >> 29);
}

static inline __attribute__((always_inline)) uint32_t ms_spu_wide_fix_lane1(
    uint32_t a, uint32_t b, uint32_t c, unsigned op)
{
    if (op == 3) c ^= 0x80000000u;
    if (op == 4) a ^= 0x80000000u;
    const double ad = ms_spu_widen1(a);
    const double bd = ms_spu_widen1(b);
    double rd;
    if (op == 0) {
        __asm__ volatile("fadd %d0, %d1, %d2" : "=w"(rd) : "w"(ad), "w"(bd));
    } else if (op == 1) {
        __asm__ volatile("fmul %d0, %d1, %d2" : "=w"(rd) : "w"(ad), "w"(bd));
    } else {
        const double cd = ms_spu_widen1(c);
        __asm__ volatile("fmadd %d0, %d1, %d2, %d3" : "=w"(rd) : "w"(ad), "w"(bd), "w"(cd));
    }
    return ms_spu_narrow1(rd);
}

/* With FPCR=RTZ, rounding first to 53 bits and then truncating to 24 bits
 * gives the same directed rounding as a single exact-to-24-bit operation.
 * FMLA keeps the product unrounded until addition. SPU operands/products
 * fit binary64's exponent range, including cancellation and exponent 255.
 * Inline asm prevents C's default-rounding assumptions from changing this.
 * The integer reference remains the independent differential-test oracle. */
static inline __attribute__((always_inline)) uint32x4_t ms_spu_wide_fix_impl(
    uint32x4_t result, uint32x4_t valid,
    uint32x4_t av, uint32x4_t bv, uint32x4_t cv, unsigned op)
{
    const uint64_t lo_ok = vgetq_lane_u64(vreinterpretq_u64_u32(valid), 0);
    const uint64_t hi_ok = vgetq_lane_u64(vreinterpretq_u64_u32(valid), 1);
    if (__builtin_expect(lo_ok == UINT64_MAX && hi_ok == 0x00000000FFFFFFFFull, 1)) {
        const uint32_t r3 = ms_spu_wide_fix_lane1(
            vgetq_lane_u32(av, 3), vgetq_lane_u32(bv, 3), vgetq_lane_u32(cv, 3), op);
        return vsetq_lane_u32(r3, result, 3);
    }
    if (lo_ok == UINT64_MAX && hi_ok == 0xFFFFFFFF00000000ull) {
        const uint32_t r2 = ms_spu_wide_fix_lane1(
            vgetq_lane_u32(av, 2), vgetq_lane_u32(bv, 2), vgetq_lane_u32(cv, 2), op);
        return vsetq_lane_u32(r2, result, 2);
    }
    if (hi_ok == UINT64_MAX && lo_ok == 0x00000000FFFFFFFFull) {
        const uint32_t r1 = ms_spu_wide_fix_lane1(
            vgetq_lane_u32(av, 1), vgetq_lane_u32(bv, 1), vgetq_lane_u32(cv, 1), op);
        return vsetq_lane_u32(r1, result, 1);
    }
    if (hi_ok == UINT64_MAX && lo_ok == 0xFFFFFFFF00000000ull) {
        const uint32_t r0 = ms_spu_wide_fix_lane1(
            vgetq_lane_u32(av, 0), vgetq_lane_u32(bv, 0), vgetq_lane_u32(cv, 0), op);
        return vsetq_lane_u32(r0, result, 0);
    }
    if (op == 3) cv = veorq_u32(cv, vdupq_n_u32(0x80000000u));
    if (op == 4) av = veorq_u32(av, vdupq_n_u32(0x80000000u));
    uint32x2_t lo_fix = vget_low_u32(result);
    if (lo_ok != UINT64_MAX) {
        float64x2_t al = ms_spu_widen(vget_low_u32(av));
        float64x2_t bl = ms_spu_widen(vget_low_u32(bv));
        float64x2_t rl;
        if (op == 0) {
            __asm__ volatile("fadd %0.2d, %1.2d, %2.2d" : "=w"(rl) : "w"(al), "w"(bl));
        } else if (op == 1) {
            __asm__ volatile("fmul %0.2d, %1.2d, %2.2d" : "=w"(rl) : "w"(al), "w"(bl));
        } else {
            rl = ms_spu_widen(vget_low_u32(cv));
            __asm__ volatile("fmla %0.2d, %1.2d, %2.2d" : "+w"(rl) : "w"(al), "w"(bl));
        }
        lo_fix = ms_spu_narrow(rl);
    }
    uint32x2_t hi_fix = vget_high_u32(result);
    if (hi_ok != UINT64_MAX) {
        float64x2_t ah = ms_spu_widen(vget_high_u32(av));
        float64x2_t bh = ms_spu_widen(vget_high_u32(bv));
        float64x2_t rh;
        if (op == 0) {
            __asm__ volatile("fadd %0.2d, %1.2d, %2.2d" : "=w"(rh) : "w"(ah), "w"(bh));
        } else if (op == 1) {
            __asm__ volatile("fmul %0.2d, %1.2d, %2.2d" : "=w"(rh) : "w"(ah), "w"(bh));
        } else {
            rh = ms_spu_widen(vget_high_u32(cv));
            __asm__ volatile("fmla %0.2d, %1.2d, %2.2d" : "+w"(rh) : "w"(ah), "w"(bh));
        }
        hi_fix = ms_spu_narrow(rh);
    }
    return vbslq_u32(valid, result, vcombine_u32(lo_fix, hi_fix));
}

MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fa(
    uint32x4_t result, uint32x4_t valid, uint32x4_t av, uint32x4_t bv)
{
    return ms_spu_wide_fix_impl(result, valid, av, bv, av, 0);
}

MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fm(
    uint32x4_t result, uint32x4_t valid, uint32x4_t av, uint32x4_t bv)
{
    return ms_spu_wide_fix_impl(result, valid, av, bv, av, 1);
}

MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fma(
    uint32x4_t result, uint32x4_t valid, uint32x4_t av, uint32x4_t bv, uint32x4_t cv)
{
    return ms_spu_wide_fix_impl(result, valid, av, bv, cv, 2);
}

MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fms(
    uint32x4_t result, uint32x4_t valid, uint32x4_t av, uint32x4_t bv, uint32x4_t cv)
{
    return ms_spu_wide_fix_impl(result, valid, av, bv, cv, 3);
}

MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fnms(
    uint32x4_t result, uint32x4_t valid, uint32x4_t av, uint32x4_t bv, uint32x4_t cv)
{
    return ms_spu_wide_fix_impl(result, valid, av, bv, cv, 4);
}

uint32x4_t ms_spu_wide_fix_vector(uint32x4_t result, uint32x4_t valid,
                                  uint32x4_t av, uint32x4_t bv, uint32x4_t cv, unsigned op)
{
    return op == 0 ? ms_spu_wide_fix_fa(result, valid, av, bv) :
           op == 1 ? ms_spu_wide_fix_fm(result, valid, av, bv) :
           op == 2 ? ms_spu_wide_fix_fma(result, valid, av, bv, cv) :
           op == 3 ? ms_spu_wide_fix_fms(result, valid, av, bv, cv) :
                     ms_spu_wide_fix_fnms(result, valid, av, bv, cv);
}

static _Thread_local int ms_spu_rtz_depth;
static _Thread_local uint64_t ms_spu_rtz_saved;

void ms_spu_exec_enter(void)
{
    if (ms_spu_rtz_depth++) return;
    ms_spu_rtz_saved = ms_rtz_enter();
}

void ms_spu_exec_leave(void)
{
    if (--ms_spu_rtz_depth) return;
    ms_rtz_leave(ms_spu_rtz_saved);
}
#endif
