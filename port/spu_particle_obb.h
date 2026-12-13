#pragma once
/* Native ARM64 RTZ fast-miss loop for MotorStorm WWS particle-vs-OBB slab
 * culling (jobmod_e5d3c4d056fe_e12E10, functions A700/A87C/A86C/ABEC).
 *
 * Only runs when the SPU thread is already in hardware RTZ mode, no interrupts
 * or transfers are pending, and all inputs for the current particle fall inside
 * the proven [2^-30, 2^30) normal range where ARM64 RTZ matches SPU extended
 * float arithmetic bit-for-bit. Any hit or out-of-range particle breaks out so
 * the original lifted A87C body executes it identically. */

#include "spu_thread_rtz.h"
#include "native_geometry.h"

#if defined(__aarch64__)

static inline __attribute__((always_inline)) uint32x4_t ms_obb_ls_load(const uint8_t* ls, uint32_t addr)
{
    return vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(ls + (addr & 0x3FFF0u))));
}

static inline __attribute__((always_inline)) uint32_t ms_obb_ls_word(const uint8_t* ls, uint32_t addr)
{
    uint32_t v;
    memcpy(&v, ls + (addr & 0x3FFFCu), 4);
    return SPU_BSWAP32(v);
}

static inline __attribute__((always_inline)) uint32x4_t ms_obb_fsub(uint32x4_t a, uint32x4_t b)
{
    uint32x4_t r;
    __asm__ volatile("fsub %0.4s, %1.4s, %2.4s" : "=w"(r) : "w"(a), "w"(b));
    return r;
}

static inline __attribute__((always_inline)) uint32x4_t ms_obb_fnms(uint32x4_t a, uint32x4_t b, uint32x4_t c)
{
    /* SPU fnms(a, b, c) = c - a*b = ARM64 fmls c, a, b. */
    __asm__ volatile("fmls %0.4s, %1.4s, %2.4s" : "+w"(c) : "w"(a), "w"(b));
    return c;
}

static inline __attribute__((always_inline)) float ms_obb_u2f(uint32_t u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static inline __attribute__((always_inline)) uint32_t ms_obb_f2u(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

static inline __attribute__((always_inline)) float ms_obb_sfmul(float a, float b)
{
    float r;
    __asm__ volatile("fmul %s0, %s1, %s2" : "=w"(r) : "w"(a), "w"(b));
    return r;
}

static inline __attribute__((always_inline)) float ms_obb_sfadd(float a, float b)
{
    float r;
    __asm__ volatile("fadd %s0, %s1, %s2" : "=w"(r) : "w"(a), "w"(b));
    return r;
}

static inline __attribute__((always_inline)) float ms_obb_sfmadd(float a, float b, float c)
{
    float r;
    __asm__ volatile("fmadd %s0, %s1, %s2, %s3" : "=w"(r) : "w"(a), "w"(b), "w"(c));
    return r;
}

static inline __attribute__((always_inline)) float ms_obb_sfmsub(float a, float b, float c)
{
    float r;
    __asm__ volatile("fmsub %s0, %s1, %s2, %s3" : "=w"(r) : "w"(a), "w"(b), "w"(c));
    return r;
}

static inline __attribute__((always_inline)) int ms_obb_in_range_u32(uint32_t u)
{
    uint32_t a = u & 0x7fffffffu;
    return u == 0u || (a >= 0x30800000u && a < 0x4e800000u);
}

static inline __attribute__((always_inline)) uint32_t ms_obb_canon_zero(float f)
{
    uint32_t u = ms_obb_f2u(f);
    return (u & 0x7fffffffu) ? u : 0u;
}

/* Keep lane predicates as vectors so checks at the same checkpoint can
 * share a reduction. Unsigned subtraction rejects values below the floor
 * by wrapping, and the zero test admits +0 only. */
static inline __attribute__((always_inline)) uint32x4_t ms_obb_range_mask(uint32x4_t v)
{
    const uint32x4_t magnitude = vandq_u32(v, vdupq_n_u32(0x7fffffffu));
    const uint32x4_t offset = vsubq_u32(magnitude, vdupq_n_u32(0x30800000u));
    return vorrq_u32(vceqzq_u32(v), vcltq_u32(offset, vdupq_n_u32(0x1e000000u)));
}

static inline __attribute__((always_inline)) int ms_obb_in_range_xyz_nonzero(uint32x4_t v)
{
    /* Strictly in [2^-30, 2^30) on lanes 0..2 (nonzero so frest never hits 0). */
    uint32x4_t a = vandq_u32(v, vdupq_n_u32(0x7fffffffu));
    const uint32x4_t offset = vsubq_u32(a, vdupq_n_u32(0x30800000u));
    uint32x4_t ok = vcltq_u32(offset, vdupq_n_u32(0x1e000000u));
    ok = vsetq_lane_u32(0xffffffffu, ok, 3);
    return vminvq_u32(ok) != 0;
}

/* Returns the number of consecutive inactive or ray-missing particles skipped.
 * Caller advances sr85 += skipped, sr80 -= skipped * 128, and jumps to ABEC
 * when sr85._u32[0] == sr86._u32[0]. Passing sr80/sr85 by value keeps them
 * eligible for specialize_spu_pipeline native-register allocation. */
static inline uint32_t ms_e12e10_a87c_fast_skip(
    spu_context* ctx,
    u128 sr80, u128 sr81, u128 sr82, u128 sr83, u128 sr84,
    u128 sr85, u128 sr86, u128 sr87, u128 sr88, u128 sr89,
    u128 sr90, u128 sr91, u128 sr93, u128 sr94, u128 sr95,
    u128 sr96, u128 sr97, u128 sr98, u128 sr101)
{
#if SPU_LS_DIAGNOSTICS
    (void)ctx; (void)sr80; (void)sr81; (void)sr82; (void)sr83; (void)sr84;
    (void)sr85; (void)sr86; (void)sr87; (void)sr88; (void)sr89; (void)sr90;
    (void)sr91; (void)sr93; (void)sr94; (void)sr95; (void)sr96; (void)sr97;
    (void)sr98; (void)sr101;
    return 0;
#else
    uint64_t mode;
    __asm__ volatile("mrs %0, fpcr" : "=r"(mode));
    if (__builtin_expect(
            !ctx->policy_mode || g_spu_trampoline_fn || !spu_hop_release_ok(ctx) ||
            (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
            (mode & 0xc00000ull) != 0xc00000ull || (mode & 0x9f02ull) != 0, 0))
        return 0;

    /* Verify loop-invariant setup constants from A700. */
    if (__builtin_expect(
            sr83._u32[0] != 4u || sr84._u32[0] != 100u ||
            sr87._u32[0] != 0x3F800001u || sr98._u32[0] != 0x3F000000u ||
            sr101._u32[0] != 0x3F800000u ||
            sr93._u32[0] != 0x0C0D0E0Fu || sr94._u32[0] != 0x08090A0Bu ||
            sr95._u32[0] != 0x04050607u || sr96._u32[0] != 0x00010203u ||
            sr97._u32[0] != 0x10111213u || sr97._u32[1] != 0x14151617u ||
            sr97._u32[2] != 0x18191A1Bu || sr97._u32[3] != 0x00010203u, 0))
        return 0;

    const uint8_t* const ls = ctx->ls;
    const uint32x4_t m0 = vld1q_u32(sr91._u32);
    const uint32x4_t m1 = vld1q_u32(sr89._u32);
    const uint32x4_t m2 = vld1q_u32(sr90._u32);
    const uint32x4_t m3 = vld1q_u32(sr88._u32);
    const uint32_t r81_base = sr81._u32[0];
    const uint32_t r82_base = sr82._u32[0];
    const uint32x4_t box_ext = ms_obb_ls_load(ls, r82_base + 0x50u);
    const uint32x4_t box_vel = ms_obb_ls_load(ls, r82_base + 0x60u);
    const uint32_t dt_u32 = ms_obb_ls_word(ls, r81_base + 1780u);

    const uint32x4_t matrix01 = vandq_u32(ms_obb_range_mask(m0), ms_obb_range_mask(m1));
    const uint32x4_t matrix23 = vandq_u32(ms_obb_range_mask(m2), ms_obb_range_mask(m3));
    const uint32x4_t box = vandq_u32(ms_obb_range_mask(box_ext), ms_obb_range_mask(box_vel));
    if (__builtin_expect(!vminvq_u32(vandq_u32(vandq_u32(matrix01, matrix23), box)) ||
                         !ms_obb_in_range_u32(dt_u32), 0))
        return 0;

    const uint32x4_t neg_ext = veorq_u32(box_ext, vdupq_n_u32(0x80000000u));
    const uint32x4_t eps_v   = vdupq_n_u32(0x33D6BF94u);
    const uint32x4_t one_ulp = vdupq_n_u32(0x3F800001u);
    const uint32x4_t dt_v    = vdupq_n_u32(dt_u32);
    const uint32_t array_base = ms_obb_ls_word(ls, r81_base + 4u);
    const uint32_t count = sr86._u32[0];
    uint32_t idx = sr85._u32[0];
    uint32_t off = sr80._u32[0];
    if (__builtin_expect(((r81_base | r82_base | array_base | off) & 15u) != 0u || idx >= count, 0))
        return 0;
    uint32_t skipped = 0;

    while (idx < count) {
        const uint32_t item = off + array_base;
        if (ms_obb_ls_word(ls, item + 100u) == 0u) {
            ++idx; off -= 128u; ++skipped;
            continue;
        }
        const uint32x4_t pos_raw = ms_obb_ls_load(ls, item);
        const uint32x4_t vel_raw = ms_obb_ls_load(ls, item + 0x30u);
        /* pos has w replaced by 1.0f; vel_adj has w replaced by 0.0f.
         * Check lanes 0..2 of pos_raw and vel_raw before doing RTZ math. */
        const uint32x4_t pos_w1 = vsetq_lane_u32(0x3F800000u, pos_raw, 3);
        const uint32x4_t vel_w0_chk = vsetq_lane_u32(0u, vel_raw, 3);
        if (__builtin_expect(
                !vminvq_u32(vandq_u32(ms_obb_range_mask(pos_w1), ms_obb_range_mask(vel_w0_chk))), 0))
            break;

        /* origin_l = (m2 * pos.z + m0 * pos.x) + (m3 * 1.0 + m1 * pos.y) */
        const uint32x4_t p_y = vdupq_laneq_u32(pos_w1, 1);
        const uint32x4_t p_x = vdupq_laneq_u32(pos_w1, 0);
        const uint32x4_t p_z = vdupq_laneq_u32(pos_w1, 2);
        const uint32x4_t p_m1 = ms_geometry_mul(m1, p_y);
        const uint32x4_t p_m0 = ms_geometry_mul(m0, p_x);
        const uint32x4_t p_31 = ms_geometry_madd(m3, vdupq_n_u32(0x3F800000u), p_m1);
        const uint32x4_t p_20 = ms_geometry_madd(m2, p_z, p_m0);
        const uint32x4_t origin_l = ms_geometry_zero(ms_geometry_add(p_20, p_31));

        /* vel_adj = ((vel - box_vel) + eps) with w = 0 */
        const uint32x4_t v_sub = ms_geometry_zero(ms_obb_fsub(vel_w0_chk, box_vel));
        const uint32x4_t v_adj = vsetq_lane_u32(0u, ms_geometry_zero(ms_geometry_add(v_sub, eps_v)), 3);
        if (__builtin_expect(!vminvq_u32(ms_obb_range_mask(v_adj)), 0))
            break;

        /* dir_l = (m2 * v.z + m0 * v.x) + (m3 * 0.0 + m1 * v.y) */
        const uint32x4_t v_x = vdupq_laneq_u32(v_adj, 0);
        const uint32x4_t v_y = vdupq_laneq_u32(v_adj, 1);
        const uint32x4_t v_z = vdupq_laneq_u32(v_adj, 2);
        const uint32x4_t d_m0 = ms_geometry_mul(m0, v_x);
        const uint32x4_t d_m1 = ms_geometry_mul(m1, v_y);
        const uint32x4_t d_20 = ms_geometry_madd(m2, v_z, d_m0);
        const uint32x4_t d_31 = ms_geometry_madd(m3, vdupq_n_u32(0u), d_m1);
        const uint32x4_t dir_l = ms_geometry_zero(ms_geometry_add(d_20, d_31));
        if (__builtin_expect(!vminvq_u32(vandq_u32(ms_obb_range_mask(origin_l), ms_obb_range_mask(dir_l))), 0))
            break;

        const uint32x4_t d_min = ms_geometry_zero(ms_obb_fsub(neg_ext, origin_l));
        const uint32x4_t d_max = ms_geometry_zero(ms_obb_fsub(box_ext, origin_l));

        /* len_sq = (dw^2 + dz^2) + (dy^2 + dx^2) — exact order of lines 48-52 */
        const uint32x4_t dir_sq = ms_geometry_mul(dir_l, dir_l);
        const float dx2 = ms_obb_u2f(vgetq_lane_u32(dir_sq, 0));
        const float dz2 = ms_obb_u2f(vgetq_lane_u32(dir_sq, 2));
        const float d1 = ms_obb_u2f(vgetq_lane_u32(dir_l, 1));
        const float d3 = ms_obb_u2f(vgetq_lane_u32(dir_l, 3));
        /* Match: sr4 = fma(rot4(dir), rot4(dir), fm(dir, dir)); sr3 = fa(rot8(sr4), sr4) */
        const float s01 = ms_obb_sfmadd(d1, d1, dx2);
        const float s23 = ms_obb_sfmadd(d3, d3, dz2);
        const uint32_t sq_u = ms_obb_canon_zero(ms_obb_sfadd(s23, s01));
        if (__builtin_expect(!sq_u || !ms_obb_in_range_u32(sq_u), 0))
            break;

        const u128 sqv = spu_splat_u32(sq_u);
        const u128 rsq = ms_thread_fi(sqv, spu_frsqest(sqv));
        const uint32_t rsq_u = rsq._u32[0];
        if (__builtin_expect(!ms_obb_in_range_u32(rsq_u), 0))
            break;

        const float rf = ms_obb_u2f(rsq_u);
        const float sf = ms_obb_u2f(sq_u);
        const float t_rs = ms_obb_sfmul(rf, sf);
        const float t_half = ms_obb_sfmul(rf, 0.5f);
        const float t_corr = ms_obb_sfmsub(rf, t_rs, ms_obb_u2f(0x3F800001u));
        const uint32_t inv_len_u = ms_obb_canon_zero(ms_obb_sfmadd(t_corr, t_half, rf));
        if (__builtin_expect(!ms_obb_in_range_u32(inv_len_u), 0))
            break;

        const uint32x4_t dir_norm = ms_geometry_zero(ms_geometry_mul(dir_l, vdupq_n_u32(inv_len_u)));
        /* Lanes 0..2 must be nonzero in-range so frest/NR never hits 0/wide. */
        if (__builtin_expect(!ms_obb_in_range_xyz_nonzero(dir_norm), 0))
            break;

        /* Set lane 3 to 1.0f for 4-wide frest/fi/NR (lane 3 is never read by slab test). */
        const uint32x4_t dn_safe = vsetq_lane_u32(0x3F800000u, dir_norm, 3);
        const u128 dn_u128 = spu__nv_u128(dn_safe);
        const u128 r_est = ms_thread_fi(dn_u128, spu_frest(dn_u128));
        const uint32x4_t r_est_v = vld1q_u32(r_est._u32);
        if (__builtin_expect(!vminvq_u32(ms_obb_range_mask(r_est_v)), 0))
            break;

        const uint32x4_t r_corr = ms_obb_fnms(dn_safe, r_est_v, one_ulp);
        const uint32x4_t inv_dir = ms_geometry_zero(ms_geometry_madd(r_corr, r_est_v, r_est_v));
        const uint32x4_t slab = vandq_u32(ms_obb_range_mask(d_min), ms_obb_range_mask(d_max));
        if (__builtin_expect(!vminvq_u32(vandq_u32(ms_obb_range_mask(inv_dir), slab)), 0))
            break;

        const uint32x4_t t_a = ms_geometry_zero(ms_geometry_mul(d_min, inv_dir));
        const uint32x4_t t_b = ms_geometry_zero(ms_geometry_mul(d_max, inv_dir));
        const uint32x4_t neg_mask = vcltq_f32(vreinterpretq_f32_u32(dir_norm), vdupq_n_f32(0.0f));
        const uint32x4_t tmin_v = vbslq_u32(neg_mask, t_b, t_a);
        const uint32x4_t tmax_v = vbslq_u32(neg_mask, t_a, t_b);

        const float a0 = ms_obb_u2f(vgetq_lane_u32(tmin_v, 0));
        const float a1 = ms_obb_u2f(vgetq_lane_u32(tmin_v, 1));
        const float a2 = ms_obb_u2f(vgetq_lane_u32(tmin_v, 2));
        const float b0 = ms_obb_u2f(vgetq_lane_u32(tmax_v, 0));
        const float b1 = ms_obb_u2f(vgetq_lane_u32(tmax_v, 1));
        const float b2 = ms_obb_u2f(vgetq_lane_u32(tmax_v, 2));

        const float r5 = (a1 > a0) ? a1 : a0;
        const float r4 = (b0 > b1) ? b1 : b0;
        const int miss_slab = (a0 > b1) | (a1 > b0) | (r5 > b2) | (a2 > r4);
        const float t_enter = (a2 > r5) ? a2 : r5;
        if (miss_slab || !(t_enter > 0.0f)) {
            ++idx; off -= 128u; ++skipped;
            continue;
        }

        /* Ray-length check (lines 98-119) */
        const uint32x4_t sc = ms_geometry_zero(ms_geometry_mul(dir_l, dt_v));
        if (__builtin_expect(!vminvq_u32(ms_obb_range_mask(sc)), 0))
            break;
        const uint32x4_t sc_sq = ms_geometry_mul(sc, sc);
        const float sc1 = ms_obb_u2f(vgetq_lane_u32(sc, 1));
        const float sc3 = ms_obb_u2f(vgetq_lane_u32(sc, 3));
        const float sc01 = ms_obb_sfmadd(sc1, sc1, ms_obb_u2f(vgetq_lane_u32(sc_sq, 0)));
        const float sc23 = ms_obb_sfmadd(sc3, sc3, ms_obb_u2f(vgetq_lane_u32(sc_sq, 2)));
        const uint32_t rl_sq_u = ms_obb_canon_zero(ms_obb_sfadd(sc23, sc01));
        if (__builtin_expect(!rl_sq_u || !ms_obb_in_range_u32(rl_sq_u), 0))
            break;

        const u128 rl_sqv = spu_splat_u32(rl_sq_u);
        const u128 rl_rec = ms_thread_fi(rl_sqv, spu_frsqest(rl_sqv));
        const uint32_t rl_rec_u = rl_rec._u32[0];
        if (__builtin_expect(!ms_obb_in_range_u32(rl_rec_u), 0))
            break;

        const float rl_r = ms_obb_u2f(rl_rec_u);
        const float rl_s = ms_obb_u2f(rl_sq_u);
        const float rl_est = ms_obb_sfmul(rl_r, rl_s);
        const float rl_corr = ms_obb_sfmsub(rl_r, rl_est, ms_obb_u2f(0x3F800001u));
        const float rl_half = ms_obb_sfmul(rl_est, 0.5f);
        const float ray_len = ms_obb_u2f(ms_obb_canon_zero(ms_obb_sfmadd(rl_corr, rl_half, rl_est)));
        if (t_enter > ray_len) {
            ++idx; off -= 128u; ++skipped;
            continue;
        }
        /* Genuine ray-OBB hit: fall through to lifted A87C body. */
        break;
    }

    if (skipped)
        ctx->steps += skipped * 2u;
    return skipped;
#endif
}

static inline __attribute__((always_inline)) u128 ms_obb_add_u32(u128 v, uint32_t delta)
{
    return spu__nv_u128(vaddq_u32(vld1q_u32(v._u32), vdupq_n_u32(delta)));
}

#endif /* __aarch64__ */
