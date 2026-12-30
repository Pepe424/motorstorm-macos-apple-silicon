#pragma once
/* Runtime half of the native e1CD90 0x1CA70 / 0x1D008 bodies that
 * tools/specialize_e1cd90_neon.py generates (#51). macOS only.
 *
 * The generated body runs the lifted operations on NEON locals with one
 * hardware instruction per float op, then commits all GPRs at once. It is exact
 * because everything the short path does not model makes it bail out:
 *  - Float operands from memory or live-in registers must have an exponent
 *    below 255, and have subnormals and -0 replaced by +0 (ms_e1cd90_canon).
 *  - Every result must be zero or a normal below 0x7f7fffff (ms_e1cd90_track).
 *    It can still be -0, which no float op here can tell from +0; canon makes
 *    it the SPU's +0 before anything else reads it.
 * On a bail the local-store writes are undone and the untouched lifted body
 * runs from the original state. */
#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON)

#include "spu_thread_rtz.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static inline int ms_e1cd90_neon_enabled(void)
{
#ifdef MOTORSTORM_SPU_E1CD90_TEST
    extern int ms_e1cd90_neon_test_enabled;
    return ms_e1cd90_neon_test_enabled;
#else
    static atomic_int cached = -1;
    int value = atomic_load_explicit(&cached, memory_order_relaxed);
    if (__builtin_expect(value < 0, 0)) {
        const char* s = getenv("MOTORSTORM_SPU_E1CD90_NEON");
        value = !(s && strcmp(s, "0") == 0);
        atomic_store_explicit(&cached, value, memory_order_relaxed);
    }
    return value;
#endif
}

#define MS_E1CD90_INLINE static inline __attribute__((always_inline))

/* The one-instruction ops need plain round-toward-zero. */
MS_E1CD90_INLINE int ms_e1cd90_rtz(void)
{
    uint64_t mode;
    __asm__ volatile("mrs %0, fpcr" : "=r"(mode));
    return (mode & 0xc00000ull) == 0xc00000ull && (mode & 0x9f02ull) == 0;
}

/* Sticky extremes of the doubled magnitudes seen so far; `low` is less one, so
 * that zero wraps to the top. */
typedef struct { uint32x4_t high, low; } ms_e1cd90_range;
MS_E1CD90_INLINE void ms_e1cd90_operand(ms_e1cd90_range* seen, uint32x4_t v)
{
    seen->high = vmaxq_u32(seen->high, vshlq_n_u32(v, 1));
}
MS_E1CD90_INLINE uint32x4_t ms_e1cd90_track(ms_e1cd90_range* seen, uint32x4_t v)
{
    const uint32x4_t twice = vshlq_n_u32(v, 1);
    seen->high = vmaxq_u32(seen->high, twice);
    seen->low = vminq_u32(seen->low, vsubq_u32(twice, vdupq_n_u32(1)));
    return v;
}
MS_E1CD90_INLINE int ms_e1cd90_exact(ms_e1cd90_range seen)
{
    return vmaxvq_u32(vorrq_u32(vcgeq_u32(seen.high, vdupq_n_u32(0xfefffffeu)),
                                vcltq_u32(seen.low, vdupq_n_u32(0x00ffffffu)))) == 0;
}

#define MS_E1CD90_BINARY(NAME, INSTRUCTION) \
MS_E1CD90_INLINE uint32x4_t NAME(ms_e1cd90_range* seen, uint32x4_t a, uint32x4_t b) { \
    uint32x4_t r; \
    __asm__ volatile(INSTRUCTION " %0.4s, %1.4s, %2.4s" : "=w"(r) : "w"(a), "w"(b)); \
    return ms_e1cd90_track(seen, r); \
}
MS_E1CD90_BINARY(ms_e1cd90_fa, "fadd")
MS_E1CD90_BINARY(ms_e1cd90_fs, "fsub")
MS_E1CD90_BINARY(ms_e1cd90_fm, "fmul")
#undef MS_E1CD90_BINARY
#define MS_E1CD90_TERNARY(NAME, INSTRUCTION) \
MS_E1CD90_INLINE uint32x4_t NAME(ms_e1cd90_range* seen, uint32x4_t a, uint32x4_t b, uint32x4_t c) { \
    __asm__ volatile(INSTRUCTION " %0.4s, %1.4s, %2.4s" : "+w"(c) : "w"(a), "w"(b)); \
    return ms_e1cd90_track(seen, c); \
}
MS_E1CD90_TERNARY(ms_e1cd90_fma, "fmla")
MS_E1CD90_TERNARY(ms_e1cd90_fnms, "fmls")
#undef MS_E1CD90_TERNARY

MS_E1CD90_INLINE uint32x4_t ms_e1cd90_canon(uint32x4_t v)
{
    return vandq_u32(v, vtstq_u32(v, vdupq_n_u32(0x7f800000u)));
}

MS_E1CD90_INLINE uint32x4_t ms_e1cd90_v(u128 v) { return vld1q_u32(v._u32); }

/* shufb with a control loaded from local store: byte selectors to host order.
 * Anything but whole-word selectors counts as out of range: mixing bytes could build an
 * exponent-255 word out of checked ones, and bit 7 selects constants. */
MS_E1CD90_INLINE uint8x16_t ms_e1cd90_control(ms_e1cd90_range* seen, uint32x4_t c)
{
    const uint32x4_t word = vandq_u32(c, vdupq_n_u32(0x1c1c1c1cu));
    const uint32x4_t same = vceqq_u32(word, vsliq_n_u32(vshrq_n_u32(word, 8), word, 24));
    const uint32x4_t whole = vceqq_u32(c, vorrq_u32(word, vdupq_n_u32(0x00010203u)));
    seen->high = vornq_u32(seen->high, vandq_u32(same, whole));
    return vandq_u8(veorq_u8(vreinterpretq_u8_u32(c), vdupq_n_u8(3)), vdupq_n_u8(31));
}
MS_E1CD90_INLINE uint32x4_t ms_e1cd90_shufb(uint32x4_t a, uint32x4_t b, uint8x16_t control)
{
    const uint8x16x2_t in = {{vreinterpretq_u8_u32(a), vreinterpretq_u8_u32(b)}};
    return vreinterpretq_u32_u8(vqtbl2q_u8(in, control));
}
/* shufb with a cwd/cwx control: word 0 of a replaces one word of b. */
MS_E1CD90_INLINE uint32x4_t ms_e1cd90_insert(uint32x4_t a, uint32x4_t b, uint32x4_t control)
{
    return vbslq_u32(vceqq_u32(control, vdupq_n_u32(0x00010203u)), vdupq_laneq_u32(a, 0), b);
}

/* One word of ms_thread_fi in integer registers, where the estimate tables are. */
MS_E1CD90_INLINE uint32_t ms_e1cd90_fi_word(uint32_t x, uint32_t estimate)
{
    const uint32_t exponent = (estimate >> 23) & 255u;
    const uint64_t base = ((estimate >> 10) & 0x1fffu) | 0x2000u;
    const uint64_t magnitude = (base << 19) - (uint64_t)(estimate & 0x3ffu) * (x & 0x7ffffu);
    const uint32_t shift = magnitude < (1ull << 32), adjusted = exponent - shift;
    const uint32_t result = (estimate & 0x80000000u) | (adjusted << 23) |
                            ((uint32_t)((magnitude << shift) >> 9) & 0x7fffffu);
    return exponent != 0 && adjusted != 0 ? result : 0;
}
/* fi(x, estimate(x)): word 0 in every word, or each word on its own. */
#define MS_E1CD90_FI0(ESTIMATE, X) __extension__ ({ \
    const uint32_t ms_x = vgetq_lane_u32(X, 0); \
    vdupq_n_u32(ms_e1cd90_fi_word(ms_x, ESTIMATE(spu_splat_u32(ms_x))._u32[0])); })
#define MS_E1CD90_FI4(ESTIMATE, X) __extension__ ({ \
    const u128 ms_x = spu__nv_u128(X), ms_e = ESTIMATE(ms_x); \
    u128 ms_r; \
    for (unsigned ms_i = 0; ms_i < 4; ++ms_i) ms_r._u32[ms_i] = ms_e1cd90_fi_word(ms_x._u32[ms_i], ms_e._u32[ms_i]); \
    vld1q_u32(ms_r._u32); })

#endif
