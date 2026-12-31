/* Complete-state differential test and microbenchmark for the native ARM64 NEON
 * fast path of jobmod_aeb1309d94e0_e1540 (0x4CC4 / 0x4BE0).
 *
 * Compares the lifted 0x4CC4/0x4BE0 loop against the native NEON path across
 * >= 1,000 randomized and edge-case skeletal hierarchies, verifying bit-exact
 * 256 KB LS, all 128 GPRs, PC, trampoline target, step count, and FPCR. */
#include "spu_helpers.h"
#include "spu_e1540_4be0.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int g_spu_ls_watch_n, g_spu_hop_fast = 1;
void* volatile g_pm_flow_ctx;
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
SPU_THREAD_LOCAL uint32_t g_spu_pch[8];
SPU_THREAD_LOCAL unsigned g_spu_pch_n;
int ms_e1540_4be0_test_enabled, ms_e1540_4be0_test_fz;
unsigned ms_e1540_4be0_test_exact;
/* 0x4CC4 <-> 0x4BE0 transfers made by the lifted code; the native loop makes none. */
static unsigned lifted_hops;

void spu_ls_watch_slow(uint32_t lsa, int write, const uint8_t* p, uint32_t pc, uint32_t lr)
{ (void)lsa; (void)write; (void)p; (void)pc; (void)lr; }
void spu_indirect_branch(spu_context* ctx)
{ fprintf(stderr, "Unexpected indirect branch to 0x%X\n", (unsigned)ctx->pc); abort(); }

#if defined(MOTORSTORM_SPU_4BE0_FULL_MODULE)
void jobmod_aeb1309d94e0_e1540_spu_func_00004BE0(spu_context* ctx);
void jobmod_aeb1309d94e0_e1540_spu_func_00004CC4(spu_context* ctx);
void jobmod_aeb1309d94e0_e1540_spu_func_00004D28(spu_context* ctx);
/* Keep the continuation outside the replay window even when reached inside a fused region. */
int ms_job_merge_test_hop(spu_context* ctx)
{
    if (ctx->pc == 0x4D28) return 0;
    ++lifted_hops;
    return 1;
}
u128 spu_rdch(spu_context* ctx, uint32_t channel)
{ fprintf(stderr, "Unexpected channel read %u at 0x%X\n", channel, (unsigned)ctx->pc); abort(); }
void spu_wrch(spu_context* ctx, uint32_t channel, u128 value)
{ (void)value; fprintf(stderr, "Unexpected channel write %u at 0x%X\n", channel, (unsigned)ctx->pc); abort(); }
#else
/* Stub target for 0x4D28 so the dispatch loop stops cleanly at loop exit. */
void jobmod_aeb1309d94e0_e1540_spu_func_00004D28(spu_context* ctx) { (void)ctx; }

#include "e1540_4be0.inc"
#endif

static uint64_t rng_state = 0x9e3779b97f4a7c15ull;
static uint32_t rand32(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)rng_state;
}

static uint64_t read_fpcr(void)
{
    uint64_t r;
    __asm__ volatile("mrs %0, fpcr" : "=r"(r));
    return r;
}

static void write_fpcr(uint64_t v)
{
    __asm__ volatile("msr fpcr, %0" :: "r"(v) : "memory");
}

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static uint32_t rand_affine_f32(void)
{
    /* Realistic skeletal transform entries in [-1.0, 1.0] (or +0.0) so deep
     * hierarchies stay well within [2^-30, 2^30) and exercise the NEON fast path. */
    uint32_t r = rand32();
    if ((r & 7u) == 0u) return 0u;
    float f = ((float)(int32_t)(r >> 8) / (float)(1 << 23)) * 0.5f;
    uint32_t u;
    memcpy(&u, &f, 4);
    return (u & 0x7fffffffu) < 0x30800000u ? 0u : u;
}

static uint32_t rand_in_range_f32(void)
{
    /* +0 or normal float in [2^-12, 2^12) (well inside [2^-30, 2^30)). */
    uint32_t r = rand32();
    if ((r & 15u) == 0u) return 0u;
    uint32_t sign = r & 0x80000000u;
    uint32_t exp = 115u + (rand32() % 24u);
    uint32_t frac = rand32() & 0x7fffffu;
    return sign | (exp << 23) | frac;
}

static uint32_t rand_edge_f32(void)
{
    static const uint32_t table[] = {
        0x00000000u, /* +0.0 */
        0x80000000u, /* -0.0 */
        0x00000001u, /* min +subnormal */
        0x80000001u, /* min -subnormal */
        0x007fffffu, /* max +subnormal */
        0x807fffffu, /* max -subnormal */
        0x00800000u, /* min +normal (2^-126) */
        0x307fffffu, /* just below 2^-30 */
        0x30800000u, /* 2^-30 */
        0x3f800000u, /* +1.0 */
        0xbf800000u, /* -1.0 */
        0x4e7fffffu, /* just below 2^30 */
        0x4e800000u, /* 2^30 */
        0x7f7fffffu, /* max IEEE normal */
        0x7f800000u, /* SPU extended exp 255 */
        0xff800000u, /* -exp 255 */
        0x7fffffffu, /* max SPU extended */
        0xffffffffu, /* -max SPU extended */
    };
    uint32_t r = rand32();
    if ((r & 3u) != 0u) return table[r % (sizeof(table) / sizeof(table[0]))];
    return rand_in_range_f32();
}

/* Everything the FZ range adds: signed zeros, subnormals, and factors whose
 * products and sums land on both sides of 2^-126, all below 2^30. */
static uint32_t rand_small_f32(void)
{
    static const uint32_t table[] = {
        0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007fffffu, 0x807fffffu,
        0x00800000u, 0x80800000u, 0x00800001u, 0x307fffffu, 0x3f800000u, 0xbf800000u,
        0x4e7fffffu, 0xce7fffffu,
    };
    const uint32_t r = rand32();
    if ((r & 3u) == 0u) return table[(r >> 8) % (sizeof(table) / sizeof(table[0]))];
    if ((r & 3u) == 1u) return rand_in_range_f32();
    return (r & 0x80000000u) | ((60u + (rand32() % 8u)) << 23) | (rand32() & 0x7fffffu);
}

static void run_4cc4_loop(spu_context* ctx)
{
    g_spu_trampoline_fn = NULL;
    lifted_hops = 0;
    ctx->pc = 0x4CC4;
    jobmod_aeb1309d94e0_e1540_spu_func_00004CC4(ctx);
    while (g_spu_trampoline_fn &&
           g_spu_trampoline_fn != jobmod_aeb1309d94e0_e1540_spu_func_00004D28) {
        void (*fn)(spu_context*) = g_spu_trampoline_fn;
        g_spu_trampoline_fn = NULL;
        ++ctx->steps;
        ++lifted_hops;
        g_spu_pch[g_spu_pch_n++ & 7u] = (uint32_t)(ctx->pc & SPU_LS_MASK);
        fn(ctx);
    }
}

typedef enum {
    HIER_RANDOM = 0,
    HIER_ROOT_ONLY,
    HIER_DEEP_CHAIN,
    HIER_MULTI_ROOT_TAIL,
    HIER_EDGE_FLOATS,
    HIER_CANCEL_ZERO,
    HIER_LS_WRAP,
    HIER_AFFINE_REALISTIC,
    HIER_ROTATION_NOISE,    /* affine with near-zero rotation entries, as real skeletons have */
    HIER_SMALL_EDGE,
} hier_kind_t;

static void setup_case(spu_context* ctx, uint8_t* ls, uint32_t nbones,
                       hier_kind_t kind, uint32_t seed_tag)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->ls = ls;
    ctx->status = SPU_STATUS_RUNNING;
    ctx->policy_mode = 1;
    ctx->image_id = 209;
    ctx->steps = 100u + seed_tag;

    /* Fill LS with deterministic non-zero pattern so any unintended write shows up. */
    for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) {
        uint32_t v = rand32();
        memcpy(ls + i, &v, 4);
    }
    /* Randomize all GPRs first (including upper lanes) so untouched regs are tested. */
    for (unsigned r = 0; r < 128; ++r) {
        for (unsigned l = 0; l < 4; ++l) ctx->gpr[r]._u32[l] = rand32();
    }

    uint32_t par_base = 0x02000u + ((rand32() & 0x3fu) << 2);
    uint32_t rtr_base = 0x06000u + ((rand32() & 0x3fu) << 4);
    uint32_t src_base = 0x10000u + ((rand32() & 0x3fu) << 4);
    uint32_t dst_base = 0x20000u + ((rand32() & 0x3fu) << 4);

    if (kind == HIER_LS_WRAP) {
        /* Place arrays across the 256 KB LS wrap boundary (0x3FFE0 -> 0x00000). */
        par_base = 0x3FFF0u;
        rtr_base = 0x3FFD0u;
        src_base = 0x3FF80u;
        dst_base = 0x3FF00u;
    }

    /* Setup 0x4B98 invariants. */
    ctx->gpr[29] = spu_splat_u32(0x00010203u);
    ctx->gpr[28] = spu_splat_u32(0x04050607u);
    ctx->gpr[27] = spu_splat_u32(0x08090A0Bu);
    ctx->gpr[26] = spu_splat_u32(0x0C0D0E0Fu);
    ctx->gpr[38] = (u128){._u32 = {0u, 0u, 0u, 0x3f800000u}};
    ctx->gpr[39] = spu_splat_u32(0u);
    ctx->gpr[40] = spu_cwd(ctx->gpr[1], 12);

    ctx->gpr[20]._u32[0] = dst_base;
    ctx->gpr[21]._u32[0] = src_base;
    ctx->gpr[23]._u32[0] = par_base;
    ctx->gpr[24]._u32[0] = rtr_base;
    ctx->gpr[25]._u32[0] = 0u;
    ctx->gpr[31]._u32[0] = nbones;
    ctx->gpr[32]._u32[0] = dst_base;

    for (uint32_t i = 0; i < nbones; ++i) {
        uint32_t parent;
        if (i == 0 || kind == HIER_ROOT_ONLY) {
            parent = i;
        } else if (kind == HIER_DEEP_CHAIN) {
            parent = i - 1u;
        } else if (kind == HIER_MULTI_ROOT_TAIL) {
            /* Force child bones followed by root bones, including root as final bone. */
            if (i + 1u == nbones || (i % 5u) == 0u) parent = i;
            else parent = rand32() % i;
        } else {
            /* Mostly child bones with occasional secondary roots. */
            parent = ((rand32() & 15u) == 0u) ? i : (rand32() % i);
        }
        spu_ls_write32(ctx, par_base + i * 4u, parent);

        for (uint32_t row = 0; row < 4; ++row) {
            u128 v;
            for (uint32_t col = 0; col < 4; ++col) {
                if (kind == HIER_EDGE_FLOATS) {
                    v._u32[col] = rand_edge_f32();
                } else if (kind == HIER_CANCEL_ZERO) {
                    /* Force exact cancellation and signed-zero products. */
                    static const uint32_t cz[] = {
                        0x00000000u, 0x3f800000u, 0xbf800000u, 0x40000000u, 0xc0000000u
                    };
                    v._u32[col] = cz[rand32() % 5u];
                } else if (kind == HIER_SMALL_EDGE) {
                    v._u32[col] = rand_small_f32();
                } else if (kind == HIER_ROTATION_NOISE && row != 3 && col != 3 && (rand32() & 1u)) {
                    /* 2^-31 down to subnormal, either sign */
                    v._u32[col] = (rand32() & 0x80000000u) | (rand32() % 0x30000000u);
                } else if (kind == HIER_AFFINE_REALISTIC || kind == HIER_ROTATION_NOISE) {
                    if (col == 3) {
                        v._u32[col] = (row == 3) ? 0x3f800000u : 0u;
                    } else if (row == 3) {
                        /* Translation in [-64, 64] */
                        float t = ((float)(int32_t)(rand32() >> 8) / (float)(1 << 23)) * 64.0f;
                        uint32_t u;
                        memcpy(&u, &t, 4);
                        v._u32[col] = (u & 0x7fffffffu) < 0x30800000u ? 0u : u;
                    } else {
                        v._u32[col] = rand_affine_f32();
                    }
                } else {
                    v._u32[col] = rand_in_range_f32();
                }
            }
            spu_ls_write128(ctx, src_base + i * 64u + row * 16u, v);
        }
    }
}

static unsigned child_total[2], exact_total[2], noise_exact[2];

static void verify_fz(spu_context* ref, spu_context* got,
                        uint8_t* ls_init, uint8_t* ls_ref, uint8_t* ls_got,
                        uint32_t nbones, hier_kind_t kind, uint32_t case_id)
{
    setup_case(ref, ls_init, nbones, kind, case_id);
    memcpy(got, ref, sizeof(*got));
    memcpy(ls_ref, ls_init, SPU_LS_SIZE);
    memcpy(ls_got, ls_init, SPU_LS_SIZE);
    ref->ls = ls_ref;
    got->ls = ls_got;

    const uint64_t rtz = (read_fpcr() & ~0x9f02ull) | 0xc00000ull;

    uint32_t pch_init[8];
    for (unsigned i = 0; i < 8; ++i) pch_init[i] = rand32();
    const unsigned pch_n_init = (case_id == 0u) ? 5u
                              : (case_id == 1u) ? 0xFFFFFFFDu
                              : (rand32() | 1u);

    write_fpcr(rtz);
    memcpy(g_spu_pch, pch_init, sizeof(pch_init));
    g_spu_pch_n = pch_n_init;
    ms_e1540_4be0_test_enabled = 0;
    run_4cc4_loop(ref);
    if (lifted_hops != ref->steps - (100u + case_id)) {
        fprintf(stderr, "FAIL case=%u nbones=%u kind=%d lifted hops=%u not all counted\n",
                case_id, nbones, kind, lifted_hops);
        abort();
    }
    void (*ref_tramp)(spu_context*) = g_spu_trampoline_fn;
    const uint64_t ref_fpcr = read_fpcr();
    uint32_t ref_pch[8];
    memcpy(ref_pch, g_spu_pch, sizeof(ref_pch));
    const unsigned ref_pch_n = g_spu_pch_n;

    write_fpcr(rtz);
    memcpy(g_spu_pch, pch_init, sizeof(pch_init));
    g_spu_pch_n = pch_n_init;
    ms_e1540_4be0_test_enabled = 1;
    ms_e1540_4be0_test_exact = 0;
    run_4cc4_loop(got);
    /* Bit-exact results could come from the lifted code: every case with a child must run natively. */
    if (lifted_hops != 0) {
        fprintf(stderr, "FAIL case=%u nbones=%u kind=%d fz=%d native path not entered (%u lifted hops)\n",
                case_id, nbones, kind, ms_e1540_4be0_test_fz, lifted_hops);
        abort();
    }
    child_total[ms_e1540_4be0_test_fz] += (got->steps - (100u + case_id) + 1u) / 2u;
    exact_total[ms_e1540_4be0_test_fz] += ms_e1540_4be0_test_exact;
    if (kind == HIER_ROTATION_NOISE) noise_exact[ms_e1540_4be0_test_fz] += ms_e1540_4be0_test_exact;
    void (*got_tramp)(spu_context*) = g_spu_trampoline_fn;
    const uint64_t got_fpcr = read_fpcr();

    if (ref_tramp != got_tramp || ref_tramp != jobmod_aeb1309d94e0_e1540_spu_func_00004D28) {
        fprintf(stderr, "FAIL case=%u nbones=%u kind=%d trampoline mismatch\n", case_id, nbones, kind);
        abort();
    }
    if (ref->pc != got->pc || ref->pc != 0x4D28) {
        fprintf(stderr, "FAIL case=%u nbones=%u kind=%d pc=0x%x vs 0x%x\n",
                case_id, nbones, kind, (unsigned)ref->pc, (unsigned)got->pc);
        abort();
    }
    if (ref->steps != got->steps) {
        fprintf(stderr, "FAIL case=%u nbones=%u kind=%d steps=%llu vs %llu\n",
                case_id, nbones, kind, (unsigned long long)ref->steps, (unsigned long long)got->steps);
        abort();
    }
    if (ref_pch_n != g_spu_pch_n || memcmp(ref_pch, g_spu_pch, sizeof(ref_pch)) != 0) {
        fprintf(stderr, "FAIL case=%u nbones=%u kind=%d pch mismatch: n=%u vs %u\n",
                case_id, nbones, kind, ref_pch_n, g_spu_pch_n);
        abort();
    }
    if (ref_fpcr != got_fpcr || got_fpcr != rtz) {
        fprintf(stderr, "FAIL case=%u nbones=%u kind=%d fpcr mismatch\n", case_id, nbones, kind);
        abort();
    }
    for (unsigned r = 0; r < 128; ++r) {
        if (memcmp(&ref->gpr[r], &got->gpr[r], sizeof(u128)) != 0) {
            fprintf(stderr, "FAIL case=%u nbones=%u kind=%d gpr[%u] mismatch:\n"
                    "  ref: %08x %08x %08x %08x\n"
                    "  got: %08x %08x %08x %08x\n",
                    case_id, nbones, kind, r,
                    ref->gpr[r]._u32[0], ref->gpr[r]._u32[1], ref->gpr[r]._u32[2], ref->gpr[r]._u32[3],
                    got->gpr[r]._u32[0], got->gpr[r]._u32[1], got->gpr[r]._u32[2], got->gpr[r]._u32[3]);
            abort();
        }
    }
    if (memcmp(ls_ref, ls_got, SPU_LS_SIZE) != 0) {
        for (uint32_t a = 0; a < SPU_LS_SIZE; a += 16) {
            if (memcmp(ls_ref + a, ls_got + a, 16) != 0) {
                fprintf(stderr, "FAIL case=%u nbones=%u kind=%d LS mismatch at 0x%05x\n",
                        case_id, nbones, kind, a);
                abort();
            }
        }
    }
}

/* The same case with the FZ range off and on. */
static void verify_case(spu_context* ref, spu_context* got,
                        uint8_t* ls_init, uint8_t* ls_ref, uint8_t* ls_got,
                        uint32_t nbones, hier_kind_t kind, uint32_t case_id)
{
    const uint64_t seed = rng_state;
    for (ms_e1540_4be0_test_fz = 0; ms_e1540_4be0_test_fz < 2; ++ms_e1540_4be0_test_fz) {
        rng_state = seed;
        verify_fz(ref, got, ls_init, ls_ref, ls_got, nbones, kind, case_id);
    }
    ms_e1540_4be0_test_fz = 1;
}

/* One decline, with the FZ range off and on and FPCR.FZ clear and set on entry:
 * nothing may change, FPCR included. */
static void expect_decline(spu_context* ctx, uint8_t* ls_snap, uint64_t mode, const char* why)
{
    static const uint32_t pch_snap[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    void (*const tramp)(spu_context*) = g_spu_trampoline_fn;
    spu_context snap;
    memcpy(&snap, ctx, sizeof(snap));
    memcpy(ls_snap, ctx->ls, SPU_LS_SIZE);
    for (unsigned c = 0; c < 4; ++c) {
        const uint64_t entry = (mode & ~(1ull << 24)) | ((uint64_t)(c >> 1) << 24);
        ms_e1540_4be0_test_fz = (int)(c & 1u);
        memcpy(g_spu_pch, pch_snap, sizeof(pch_snap));
        g_spu_pch_n = 13u;
        write_fpcr(entry);
        const int taken = ms_e1540_4cc4_native(ctx);
        const uint64_t after = read_fpcr();
        if (taken || after != entry) {
            fprintf(stderr, "FAIL decline '%s' fz=%u: taken=%d fpcr=0x%08llx -> 0x%08llx\n",
                    why, c & 1u, taken, (unsigned long long)entry, (unsigned long long)after);
            abort();
        }
        assert(memcmp(&snap, ctx, sizeof(snap)) == 0 && memcmp(ls_snap, ctx->ls, SPU_LS_SIZE) == 0);
        assert(g_spu_pch_n == 13u && memcmp(g_spu_pch, pch_snap, sizeof(pch_snap)) == 0);
        assert(g_spu_trampoline_fn == tramp);
    }
}

/* Each case breaks one condition of an otherwise accepted context, then repairs it. */
static void check_guard_declines(spu_context* ctx, uint8_t* ls, uint8_t* ls_snap)
{
    const uint64_t saved = read_fpcr();
    const uint64_t rtz = (saved & ~0x9f02ull) | 0xc00000ull;

    setup_case(ctx, ls, 8, HIER_RANDOM, 9999);
    ctx->pc = 0x4CC4;    /* PC 0 is a decline of its own and would hide the others */

    ctx->gpr[31]._u32[0] = 0u;
    expect_decline(ctx, ls_snap, rtz, "0 bones");
    ctx->gpr[31]._u32[0] = 4097u;
    expect_decline(ctx, ls_snap, rtz, "4097 bones");
    ctx->gpr[31]._u32[0] = 8u;

    expect_decline(ctx, ls_snap, rtz & ~0xc00000ull, "FPCR not RTZ");
    expect_decline(ctx, ls_snap, rtz | 0x100ull, "FPCR trap enabled");

    ctx->policy_mode = 0;
    expect_decline(ctx, ls_snap, rtz, "policy_mode 0");
    ctx->policy_mode = 1;

    g_spu_trampoline_fn = jobmod_aeb1309d94e0_e1540_spu_func_00004D28;
    expect_decline(ctx, ls_snap, rtz, "pending transfer");
    g_spu_trampoline_fn = NULL;

    ctx->pc = 0;
    expect_decline(ctx, ls_snap, rtz, "PC 0");
    ctx->pc = 0x4CC4;

    ctx->int_enable = 1; ctx->event_status = 1; ctx->event_mask = 1;
    expect_decline(ctx, ls_snap, rtz, "pending interrupt");
    ctx->int_enable = 0;

    ctx->gpr[23]._u32[0] += 1u;
    expect_decline(ctx, ls_snap, rtz, "misaligned parent pointer");
    ctx->gpr[23]._u32[0] -= 1u;

    for (unsigned r = 26; r <= 29; ++r) {
        ctx->gpr[r]._u32[2] ^= 1u;
        expect_decline(ctx, ls_snap, rtz, "altered shuffle mask");
        ctx->gpr[r]._u32[2] ^= 1u;
    }

    /* The repaired context is accepted, so each decline above had only its own cause. */
    write_fpcr(rtz);
    assert(ms_e1540_4cc4_native(ctx) == 1);
    write_fpcr(saved);
}

static void run_microbench(spu_context* ctx, uint8_t* ls, uint32_t nbones, uint32_t iters, hier_kind_t kind)
{
    const uint64_t rtz = (read_fpcr() & ~0x9f02ull) | 0xc00000ull;
    setup_case(ctx, ls, nbones, kind, 12345);
    /* Force realistic single-root tree (bone 0 = root, bones 1..N-1 = children). */
    const uint32_t par_base = ctx->gpr[23]._u32[0];
    spu_ls_write32(ctx, par_base, 0u);
    for (uint32_t i = 1; i < nbones; ++i) {
        spu_ls_write32(ctx, par_base + i * 4u, (i - 1u) / 2u);
    }
    const u128 g20 = ctx->gpr[20], g21 = ctx->gpr[21], g23 = ctx->gpr[23];
    const u128 g24 = ctx->gpr[24], g25 = ctx->gpr[25];

    /* Warmup */
    write_fpcr(rtz);
    for (uint32_t i = 0; i < 128; ++i) {
        ctx->gpr[20] = g20; ctx->gpr[21] = g21; ctx->gpr[23] = g23;
        ctx->gpr[24] = g24; ctx->gpr[25] = g25; ctx->steps = 0;
        ms_e1540_4be0_test_enabled = 0; run_4cc4_loop(ctx);
        ctx->gpr[20] = g20; ctx->gpr[21] = g21; ctx->gpr[23] = g23;
        ctx->gpr[24] = g24; ctx->gpr[25] = g25; ctx->steps = 0;
        ms_e1540_4be0_test_enabled = 1; run_4cc4_loop(ctx);
    }

    uint64_t t0 = now_ns();
    ms_e1540_4be0_test_enabled = 0;
    for (uint32_t i = 0; i < iters; ++i) {
        ctx->gpr[20] = g20; ctx->gpr[21] = g21; ctx->gpr[23] = g23;
        ctx->gpr[24] = g24; ctx->gpr[25] = g25; ctx->steps = 0;
        run_4cc4_loop(ctx);
    }
    uint64_t t1 = now_ns();

    ms_e1540_4be0_test_enabled = 1;
    uint64_t t2 = now_ns();
    for (uint32_t i = 0; i < iters; ++i) {
        ctx->gpr[20] = g20; ctx->gpr[21] = g21; ctx->gpr[23] = g23;
        ctx->gpr[24] = g24; ctx->gpr[25] = g25; ctx->steps = 0;
        run_4cc4_loop(ctx);
    }
    uint64_t t3 = now_ns();

    double lifted_ns = (double)(t1 - t0) / (double)iters;
    double native_ns = (double)(t3 - t2) / (double)iters;
    printf("BENCH %3u bones (%u iters): lifted = %7.1f ns/iter (%5.2f ns/bone), "
           "native = %6.1f ns/iter (%5.2f ns/bone), speedup = %.2fx\n",
           nbones, iters, lifted_ns, lifted_ns / nbones,
           native_ns, native_ns / nbones, lifted_ns / native_ns);
}

int main(void)
{
    spu_context* ref = calloc(1, sizeof(*ref));
    spu_context* got = calloc(1, sizeof(*got));
    uint8_t* ls_init = malloc(SPU_LS_SIZE);
    uint8_t* ls_ref  = malloc(SPU_LS_SIZE);
    uint8_t* ls_got  = malloc(SPU_LS_SIZE);
    assert(ref && got && ls_init && ls_ref && ls_got);

    const uint64_t saved_fpcr = read_fpcr();
    check_guard_declines(ref, ls_init, ls_ref);

    uint32_t total = 0;
    const uint32_t sizes[] = {1, 2, 4, 16, 64, 128, 256};

    /* Structured edge-case matrix across all sizes and kinds. */
    for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
        for (int k = 0; k <= HIER_SMALL_EDGE; ++k) {
            uint32_t nb = sizes[s];
            /* For LS wrap, keep bone count bounded so par/rtr/src/dst wrap cleanly. */
            if (k == HIER_LS_WRAP && nb > 64) nb = 64;
            for (uint32_t rep = 0; rep < 10; ++rep) {
                verify_case(ref, got, ls_init, ls_ref, ls_got, nb, (hier_kind_t)k, total++);
            }
        }
    }

    /* Randomized hierarchies up to 1,200 total cases. */
    while (total < 1200) {
        uint32_t nb = 1u + (rand32() % 256u);
        hier_kind_t k = (hier_kind_t)(rand32() % (HIER_SMALL_EDGE + 1));
        if (k == HIER_LS_WRAP && nb > 64) nb = 64;
        verify_case(ref, got, ls_init, ls_ref, ls_got, nb, k, total++);
    }

    /* Boundary test at the 4096-bone fast-path maximum. */
    verify_case(ref, got, ls_init, ls_ref, ls_got, 4096u, HIER_AFFINE_REALISTIC, total++);
    verify_case(ref, got, ls_init, ls_ref, ls_got, 4096u, HIER_MULTI_ROOT_TAIL, total++);

    /* Bit-exact results alone could come from the fallback: require the fast path. */
    for (int fz = 0; fz < 2; ++fz)
        printf("FZ range %s: %u of %u child bones took the exact fallback (%u with rotation noise)\n",
               fz ? "on" : "off", exact_total[fz], child_total[fz], noise_exact[fz]);
    assert(noise_exact[0] > 0 && noise_exact[1] == 0);
    assert(exact_total[1] > 0 && exact_total[1] < exact_total[0]);

    printf("PASS %u differential cases (0/1/2/4/16/64/128/256/4096 bones, root-only, deep chains, "
           "multi-root, edge/subnormal/exp255 floats, zero cancellation, LS wrapping, guard declines): "
           "100%% bit-exact LS + GPR[0..127] + PC + pch[0..7] + trampoline + steps + FPCR\n",
           total);

    for (int noise = 0; noise < 2; ++noise)
        for (ms_e1540_4be0_test_fz = 0; ms_e1540_4be0_test_fz < 2; ++ms_e1540_4be0_test_fz) {
            const hier_kind_t kind = noise ? HIER_ROTATION_NOISE : HIER_AFFINE_REALISTIC;
            printf("%s, FZ range %s\n", noise ? "rotation noise" : "affine", ms_e1540_4be0_test_fz ? "on" : "off");
            run_microbench(ref, ls_init, 16,  50000, kind);
            run_microbench(ref, ls_init, 64,  20000, kind);
            run_microbench(ref, ls_init, 256,  5000, kind);
        }

    write_fpcr(saved_fpcr);
    free(ref); free(got); free(ls_init); free(ls_ref); free(ls_got);
    return 0;
}
