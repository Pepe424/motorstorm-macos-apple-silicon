/* Bit-exact check of the thread-RTZ SPU helpers against the integer reference.
 * Synthetic vectors only; not a gameplay measurement. */
#define MOTORSTORM_SPU_THREAD_RTZ_NO_MACROS
#include "spu_thread_rtz.h"
#include "spu_float_scope.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

static uint64_t seed = 0x9e3779b97f4a7c15ull;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (uint32_t)seed; }
static uint64_t fpcr(void) { uint64_t r; __asm__ volatile("mrs %0, fpcr" : "=r"(r)); return r; }
static uint32_t pick(void) {
    const uint32_t r = rnd(), k = r & 15;
    if (k == 0) return 0;
    if (k == 1) return 0x80000000u;
    if (k == 2) return r & 0x807fffffu;
    if (k == 3) return (r & 0x807fffffu) | 0x7f800000u;
    if (k == 4) return (rnd() & 0x80000000u) | ((1 + rnd() % 30) << 23) | (rnd() & 0x7fffff);
    if (k == 5) return (rnd() & 0x80000000u) | ((224 + rnd() % 31) << 23) | (rnd() & 0x7fffff);
    if (k < 10) return (rnd() & 0x80000000u) | ((112 + rnd() % 32) << 23) | (rnd() & 0x7fffff);
    return rnd();
}
static void fill(u128* a, u128* b, u128* c, int cancel) {
    for (int i = 0; i < 4; i++) { a->_u32[i] = pick(); b->_u32[i] = pick(); c->_u32[i] = pick(); }
    if (cancel) for (int i = 0; i < 4; i++) c->_u32[i] = a->_u32[i] ^ (rnd() & 7);
}

#define CHECK3(OP, REF, A, B, C) do { \
    const u128 got = OP(A, B, C), exp = REF(A, B, C); \
    if (memcmp(&got, &exp, 16)) { \
        fprintf(stderr, "FAIL %s %08x %08x %08x -> %08x vs %08x\n", #OP, \
                (A)._u32[0], (B)._u32[0], (C)._u32[0], got._u32[0], exp._u32[0]); \
        return 1; \
    } \
} while (0)
#define CHECK2(OP, REF, A, B) do { \
    const u128 got = OP(A, B), exp = REF(A, B); \
    if (memcmp(&got, &exp, 16)) { \
        fprintf(stderr, "FAIL %s %08x %08x -> %08x vs %08x\n", #OP, \
                (A)._u32[0], (B)._u32[0], got._u32[0], exp._u32[0]); \
        return 1; \
    } \
} while (0)

/* Lanes the ordinary path hands to the wide operation: an exponent-255 operand,
 * or a magnitude at or above the largest finite IEEE single. */
static uint32x4_t wide_lanes(u128 a, u128 b, u128 c, u128 want, unsigned op) {
    uint32x4_t need = vdupq_n_u32(0);
    const u128 in[] = {a, b, op > 1 ? c : a};
    for (unsigned i = 0; i < 3; ++i)
        need = vorrq_u32(need, vcgeq_u32(vshlq_n_u32(vld1q_u32(in[i]._u32), 1), vdupq_n_u32(0xff000000u)));
    return vorrq_u32(need, vcgeq_u32(vshlq_n_u32(vld1q_u32(want._u32), 1), vdupq_n_u32(0xfefffffeu)));
}

/* Exercise the wide operation directly on every lane it may be given, with
 * mixed valid/invalid lane selections. */
static void check_wide(u128 a, u128 b, u128 c) {
    const u128 want[] = {spu_fa_ref(a,b), spu_fm_ref(a,b),
        spu_fma_ref(a,b,c), spu_fms_ref(a,b,c), spu_fnms_ref(a,b,c)};
    const uint32x4_t sentinel = {0xdeadbeef, 0x01020304, 0xabcdef01, 0x76543210};
    const uint32x4_t masks[] = {
        {0, 0, 0, 0},
        {~0u, 0, ~0u, 0},
        {~0u, ~0u, ~0u, 0},
        {~0u, ~0u, 0, ~0u},
        {~0u, 0, ~0u, ~0u},
        {0, ~0u, ~0u, ~0u},
    };
    for (unsigned op = 0; op < 5; ++op) {
        const uint32x4_t need = wide_lanes(a, b, c, want[op], op);
        if (vmaxvq_u32(need) == 0) continue;
        for (unsigned m = 0; m < sizeof masks / sizeof masks[0]; ++m) {
            const uint32x4_t valid = vornq_u32(masks[m], need);
            const u128 got = spu__nv_u128(ms_spu_wide_fix(sentinel, valid, a, b, c, op));
            const u128 expected = spu__nv_u128(vbslq_u32(valid, sentinel, vld1q_u32(want[op]._u32)));
            if (memcmp(&got, &expected, 16)) { fprintf(stderr, "FAIL wide op=%u lane selection %u\n", op, m); abort(); }
        }
    }
}

/* Every (a, b, c) biased-exponent triple with random signs and fractions, then
 * the same exponent pairs with c forced onto -a*b (+- a few last bits). Covers
 * the sticky clamp, cancellation and saturation. */
static void check_exponents(void) {
    for (unsigned ea = 0; ea < 256; ++ea) for (unsigned eb = 0; eb < 256; ++eb) {
        u128 a, b, c;
        for (unsigned ec = 0; ec < 256; ++ec) {
            for (unsigned i = 0; i < 4; ++i) {
                a._u32[i] = (ea << 23) | (rnd() & 0x807fffffu);
                b._u32[i] = (eb << 23) | (rnd() & 0x807fffffu);
                c._u32[i] = (ec << 23) | (rnd() & 0x807fffffu);
            }
            const u128 want[] = {spu_fa_ref(a,b), spu_fm_ref(a,b),
                spu_fma_ref(a,b,c), spu_fms_ref(a,b,c), spu_fnms_ref(a,b,c)};
            const u128 got[] = {ms_thread_fa(a,b), ms_thread_fm(a,b),
                ms_thread_fma(a,b,c), ms_thread_fms(a,b,c), ms_thread_fnms(a,b,c)};
            if (memcmp(got, want, sizeof want)) {
                fprintf(stderr, "FAIL exponent triple %u %u %u\n", ea, eb, ec); abort();
            }
        }
        for (unsigned rep = 0; rep < 16; ++rep) {
            for (unsigned i = 0; i < 4; ++i) {
                a._u32[i] = (ea << 23) | (rnd() & 0x807fffffu);
                b._u32[i] = (eb << 23) | (rnd() & 0x807fffffu);
            }
            c = spu_fm_ref(a, b);
            for (unsigned i = 0; i < 4; ++i) c._u32[i] = (c._u32[i] ^ 0x80000000u) + (rnd() % 5) - 2;
            check_wide(a, b, c);
            for (unsigned i = 0; i < 4; ++i) c._u32[i] ^= 0x80000000u;
            check_wide(a, b, c);
        }
    }
}

int main(void) {
    const uint64_t host = fpcr();
    const long n = 8000000;
    ms_spu_exec_enter();
    ms_spu_exec_enter();
    if ((fpcr() & 0xc00000ull) != 0xc00000ull) {
        fprintf(stderr, "FAIL FPCR is not RTZ after enter\n");
        return 1;
    }
    const uint32_t edges[] = {0, 0x80000000u, 1, 0x807fffffu, 0x00800000u,
        0x00800001u, 0x80800000u, 0x3f7fffffu, 0x3f800000u, 0xbf800000u,
        0x3f800001u, 0x7f7fffffu, 0xff7fffffu, 0x7f800000u, 0xff800000u,
        0x7fffffffu, 0xffffffffu};
    for (unsigned x=0; x<sizeof edges/sizeof edges[0]; ++x)
    for (unsigned y=0; y<sizeof edges/sizeof edges[0]; ++y)
    for (unsigned z=0; z<sizeof edges/sizeof edges[0]; ++z) {
        u128 a=spu__nv_u128(vdupq_n_u32(edges[x]));
        u128 b=spu__nv_u128(vdupq_n_u32(edges[y]));
        u128 c=spu__nv_u128(vdupq_n_u32(edges[z]));
        check_wide(a,b,c);
    }
    /* Every exponent pair, both signs, tiny opposite addends and cancellation.
     * These expose rounding at 24-bit boundaries and at Smin/Smax. */
    for (unsigned ea=0; ea<256; ++ea) for (unsigned eb=0; eb<256; ++eb) {
        u128 a,b,c;
        for (unsigned lane=0; lane<4; ++lane) {
            a._u32[lane]=(ea<<23) | ((lane&1)?0x7fffffu:0) | ((lane&2)?0x80000000u:0);
            b._u32[lane]=(eb<<23) | ((lane&2)?0x7fffffu:0) | ((lane&1)?0x80000000u:0);
            c._u32[lane]=a._u32[lane]^0x80000000u;
        }
        check_wide(a,b,c);
    }
    check_exponents();
    for (long i = 0; i < n; i++) {
        u128 a, b, c;
        fill(&a, &b, &c, (i & 7) == 0);
        CHECK2(ms_thread_fa, spu_fa_ref, a, b);
        CHECK2(ms_thread_fs, spu_fs_ref, a, b);
        CHECK2(ms_thread_fm, spu_fm_ref, a, b);
        CHECK2(ms_thread_fi, spu_fi, a, b);
        CHECK3(ms_thread_fma, spu_fma_ref, a, b, c);
        CHECK3(ms_thread_fms, spu_fms_ref, a, b, c);
        CHECK3(ms_thread_fnms, spu_fnms_ref, a, b, c);
        if (!(i & 15)) check_wide(a,b,c);
    }
    ms_spu_exec_leave();
    if ((fpcr() & 0xc00000ull) != 0xc00000ull) {
        fprintf(stderr, "FAIL nested leave dropped RTZ\n");
        return 1;
    }
    ms_spu_exec_leave();
    if (fpcr() != host) {
        fprintf(stderr, "FAIL host FPCR not restored: %llx vs %llx\n",
                (unsigned long long)fpcr(), (unsigned long long)host);
        return 1;
    }
    printf("PASS %ld vectors x 6 ops, wide edge/random cases, 16777216 exponent triples, 2097152 cancellations, lane masks, nested enter/leave, host FPCR restored (wide=%d)\n", n, ms_spu_wide_rtz);
    return 0;
}
