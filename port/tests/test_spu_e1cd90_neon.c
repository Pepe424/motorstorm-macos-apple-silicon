/* Complete-state differential test and microbenchmark for the native NEON bodies
 * of jobmod_cf284ea1fded_e1CD90 0x1CA70 and 0x1D008 (#51).
 *
 * e1cd90_neon.inc holds the generated module's 0x1CA70..0x1D1D8 blocks. The
 * lifted fallback is the reference: each case runs with the native bodies off
 * and on, and compares 256 KB of local store, the whole context (all GPRs, PC,
 * steps), the trampoline target and FPCR. */
#include "spu_helpers.h"
#include "spu_e1cd90_neon.h"
#include <assert.h>
#include <stdio.h>
#include <time.h>

int g_spu_ls_watch_n, g_spu_hop_fast = 1;
void* volatile g_pm_flow_ctx;
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int ms_e1cd90_neon_test_enabled;

void spu_ls_watch_slow(uint32_t lsa, int write, const uint8_t* p, uint32_t pc, uint32_t lr)
{ (void)lsa; (void)write; (void)p; (void)pc; (void)lr; }

#define FN(PC) jobmod_cf284ea1fded_e1CD90_spu_func_000##PC
void FN(1CA70)(spu_context*); void FN(1CDE8)(spu_context*); void FN(1CFB0)(spu_context*);
void FN(1D008)(spu_context*); void FN(1D1A8)(spu_context*); void FN(1D1D8)(spu_context*);
/* The chain ends here; the real block stores r6 and returns to the caller. */
void FN(1D198)(spu_context* ctx) { (void)ctx; }
#include "e1cd90_neon.inc"

static uint64_t rng = 0x9e3779b97f4a7c15ull;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)(rng >> 16); }
enum { FZ = 1 << 24 };
static uint64_t read_fpcr(void) { uint64_t r; __asm__ volatile("mrs %0, fpcr" : "=r"(r)); return r; }
static void write_fpcr(uint64_t v) { __asm__ volatile("msr fpcr, %0" :: "r"(v) : "memory"); }
static double now(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

typedef enum { PHYSICAL, AXIS, STILL, WIDE_RANGE, EDGE, OVERFLOWING, KINDS } kind_t;
static const char* const kind_name[] = {"physical", "axis-aligned", "still", "wide-range", "edge", "overflowing"};

static uint32_t value(kind_t kind)
{
    static const uint32_t edge[] = {0, 0x80000000u, 1, 0x80000001u, 0x007fffffu, 0x807fffffu, 0x00800000u,
        0x80800000u, 0x3f800000u, 0xbf800000u, 0x3f7fffffu, 0x7f7fffffu, 0xff7fffffu, 0x7f800000u,
        0xff800000u, 0x7f800001u, 0x7fc00000u, 0x7fffffffu, 0xffffffffu};
    const uint32_t r = rnd(), sign_fraction = r & 0x807fffffu;
    switch (kind) {
    case AXIS: return (rnd() & 3) ? (rnd() & 0x80000000u) : sign_fraction | ((120 + rnd() % 14) << 23);
    case STILL: return rnd() & 0x80000000u;
    case WIDE_RANGE: return sign_fraction | ((90 + rnd() % 75) << 23);
    case EDGE: return (rnd() & 7) ? sign_fraction | ((118 + rnd() % 18) << 23) : edge[rnd() % (sizeof edge / sizeof edge[0])];
    case OVERFLOWING: return (rnd() & 15) ? sign_fraction | ((118 + rnd() % 18) << 23) : sign_fraction | ((150 + rnd() % 105) << 23);
    default: return sign_fraction | ((118 + rnd() % 18) << 23);
    }
}

static void setup(spu_context* ctx, uint8_t* ls, kind_t kind)
{
    memset(ctx, 0, sizeof *ctx);
    ctx->ls = ls;
    ctx->status = SPU_STATUS_RUNNING;
    ctx->policy_mode = 1;
    ctx->steps = rnd();
    /* 0x1D008 and the blocks between take float vectors straight from these. */
    for (unsigned r = 0; r < 128; ++r) for (unsigned i = 0; i < 4; ++i) ctx->gpr[r]._u32[i] = value(kind);

    /* yzx, zxy and xyz-with-second-w selectors; sometimes arbitrary controls. */
    u128 control[3] = {{._u32 = {0x04050607u, 0x08090A0Bu, 0x00010203u, 0x0C0D0E0Fu}},
                       {._u32 = {0x08090A0Bu, 0x00010203u, 0x04050607u, 0x0C0D0E0Fu}},
                       {._u32 = {0x00010203u, 0x04050607u, 0x08090A0Bu, 0x1C1D1E1Fu}}};
    for (unsigned k = 0; k < 3; ++k) {
        const uint32_t odd = rnd() & 255;
        for (unsigned i = 0; odd < 2 && i < 16; ++i) control[k]._u8[i] = (uint8_t)(rnd() & (odd ? 0x1f : 0xff));
        if (odd == 2) for (unsigned i = 0; i < 4; ++i) control[k]._u32[i] = 0x00010203u + 0x04040404u * (rnd() & 7);
        spu_ls_write128(ctx, 0x21060u + k * 16u, control[k]);
    }
    /* Object base: mostly aligned, sometimes odd, wrapping, or over the controls. */
    uint32_t base = 0x24000u + (rnd() & 0xfffu) * 16u;
    const uint32_t place = rnd() & 63;
    if (place == 0) base += rnd() & 15;
    if (place == 1) base = 0x40000u - (rnd() & 0x3fu) * 16u;
    if (place == 2) base = 0x21080u - (rnd() & 0x21u) * 16u;
    for (uint32_t offset = 0; offset < 0x220u; offset += 4)
        if (place != 2 || ((base + offset) & 0x3ffc0u) != 0x21040u) spu_ls_write32(ctx, base + offset, value(kind));
    ctx->gpr[3]._u32[0] = ctx->gpr[22]._u32[0] = base;
    ctx->gpr[43]._u32[0] = base + 80u;
    ctx->gpr[44]._u32[0] = base + 144u;
    ctx->gpr[1]._u32[0] = 0x3f000u + (rnd() & 0xffu) * 16u + ((rnd() & 63) ? 0 : (rnd() & 15));
}

typedef void (*block_t)(spu_context*);

/* Runs one block, or with `chain` everything up to 0x1D198. */
static block_t run(spu_context* ctx, block_t start, int chain, int native)
{
    ms_e1cd90_neon_test_enabled = native;
    g_spu_trampoline_fn = NULL;
    start(ctx);
    while (chain && g_spu_trampoline_fn != FN(1D198)) {
        const block_t next = g_spu_trampoline_fn;
        g_spu_trampoline_fn = NULL;
        ++ctx->steps;
        next(ctx);
    }
    return g_spu_trampoline_fn;
}

static uint8_t ls_init[SPU_LS_SIZE], ls_ref[SPU_LS_SIZE], ls_got[SPU_LS_SIZE], ls_try[SPU_LS_SIZE];

/* Calls the native body alone on `init` with ls_init: it either completes or
 * leaves local store, context, trampoline and FPCR untouched. */
static int try_native(uint64_t fpcr, block_t start, const spu_context* init, const char* what)
{
    static spu_context before, attempt;
    memcpy(ls_try, ls_init, SPU_LS_SIZE);
    before = *init;
    before.ls = ls_try;
    attempt = before;
    g_spu_trampoline_fn = NULL;
    write_fpcr(fpcr);
    const int done = start == FN(1CA70) ? ms_e1cd90_native_0001CA70(&attempt) : ms_e1cd90_native_0001D008(&attempt);
    if (!done && (g_spu_trampoline_fn || read_fpcr() != fpcr || memcmp(&before, &attempt, sizeof before) ||
                  memcmp(ls_try, ls_init, SPU_LS_SIZE))) {
        fprintf(stderr, "FAIL %s: declined run left state behind\n", what);
        abort();
    }
    return done;
}

/* From a state the native body completes, one bad control word or a host
 * rounding mode other than RTZ must each be enough to decline. */
static void check_declines(uint64_t rtz, block_t start)
{
    /* Swapped bytes, a byte of another word, a constant selector: all in the low
     * mantissa bytes, so that no range check can decline in the validator's place. */
    static const uint32_t bad[] = {0x00000101u, 0x0000000cu, 0x00000080u};
    const uint64_t nearest = rtz & ~0xc00000ull;
    const uint64_t modes[] = {nearest, nearest | 0x400000u, nearest | 0x800000u, nearest | FZ};
    static spu_context ctx;
    do setup(&ctx, ls_init, PHYSICAL); while (!try_native(rtz, start, &ctx, "setup"));
    for (uint32_t at = 0x21060u; at < 0x21090u; at += 4) for (unsigned k = 0; k < 3; ++k) {
        char what[48];
        snprintf(what, sizeof what, "control word 0x%x ^ 0x%x", at, bad[k]);
        const uint32_t good = spu_ls_read32(&ctx, at);
        spu_ls_write32(&ctx, at, good ^ bad[k]);
        if (try_native(rtz, start, &ctx, what)) { fprintf(stderr, "FAIL %s accepted\n", what); abort(); }
        spu_ls_write32(&ctx, at, good);
    }
    for (unsigned k = 0; k < sizeof modes / sizeof modes[0]; ++k) {
        char what[48];
        snprintf(what, sizeof what, "FPCR 0x%llx", (unsigned long long)modes[k]);
        const int done = try_native(modes[k], start, &ctx, what);
        write_fpcr(rtz);
        if (done) { fprintf(stderr, "FAIL %s accepted\n", what); abort(); }
    }
    assert(try_native(rtz, start, &ctx, "restored"));
}

static void check(uint64_t fpcr, uint32_t id, kind_t kind, block_t start, int chain, uint32_t native[KINDS])
{
    static spu_context ref, got, init;
    setup(&ref, ls_init, kind);
    memcpy(ls_ref, ls_init, SPU_LS_SIZE);
    memcpy(ls_got, ls_init, SPU_LS_SIZE);
    got = init = ref;
    ref.ls = ls_ref;
    got.ls = ls_got;
    write_fpcr(fpcr);
    const block_t want = run(&ref, start, chain, 0), have = run(&got, start, chain, 1);
    got.ls = ref.ls;
    const char* what = want != have ? "trampoline" : read_fpcr() != fpcr ? "FPCR"
        : memcmp(ls_ref, ls_got, SPU_LS_SIZE) ? "local store" : memcmp(&ref, &got, sizeof ref) ? "context" : NULL;
    if (what) {
        fprintf(stderr, "FAIL case %u (%s, %s): %s differs\n", id, kind_name[kind],
                chain ? "chain" : start == FN(1CA70) ? "1CA70" : "1D008", what);
        for (unsigned r = 0; r < 128; ++r) if (memcmp(&ref.gpr[r], &got.gpr[r], 16))
            fprintf(stderr, "  r%u %08x %08x %08x %08x vs %08x %08x %08x %08x\n", r,
                    ref.gpr[r]._u32[0], ref.gpr[r]._u32[1], ref.gpr[r]._u32[2], ref.gpr[r]._u32[3],
                    got.gpr[r]._u32[0], got.gpr[r]._u32[1], got.gpr[r]._u32[2], got.gpr[r]._u32[3]);
        abort();
    }
    if (chain) return;
    char what_case[24];
    snprintf(what_case, sizeof what_case, "case %u", id);
    native[kind] += (uint32_t)try_native(fpcr, start, &init, what_case);
}

/* Best of 9 over 64 states that the native body completes (or, for STILL,
 * declines); the state reset is timed alone and subtracted. */
static void bench(uint64_t rtz, kind_t kind, block_t start, const char* label)
{
    enum { STATES = 64, ROUNDS = 400, OBJECT = 0x220 };
    static spu_context state[STATES], ctx;
    static uint8_t object[STATES][OBJECT], control[STATES][48];
    write_fpcr(rtz);
    for (unsigned s = 0; s < STATES;) {
        setup(&state[s], ls_init, kind);
        const uint32_t base = state[s].gpr[22]._u32[0];
        if ((base & 15u) || base < 0x24000u || base > SPU_LS_SIZE - OBJECT) continue;
        memcpy(object[s], ls_init + base, OBJECT);
        memcpy(control[s], ls_init + 0x21060, 48);
        ctx = state[s];
        const int done = start == FN(1CA70) ? ms_e1cd90_native_0001CA70(&ctx) : ms_e1cd90_native_0001D008(&ctx);
        s += done == (kind != STILL);
    }
    double best[3] = {1e18, 1e18, 1e18};
    for (unsigned k = 0; k < 27; ++k) {
        const unsigned arm = k % 3; /* 0 reset only, 1 lifted, 2 native */
        ms_e1cd90_neon_test_enabled = arm == 2;
        const double t = now();
        for (unsigned i = 0; i < ROUNDS; ++i) for (unsigned s = 0; s < STATES; ++s) {
            memcpy(ctx.gpr, state[s].gpr, 45 * sizeof(u128));
            memcpy(ls_init + ctx.gpr[22]._u32[0], object[s], OBJECT);
            memcpy(ls_init + 0x21060, control[s], 48);
            __asm__ volatile("" ::: "memory");
            if (arm) start(&ctx);
        }
        const double each = (now() - t) / (ROUNDS * STATES);
        if (each < best[arm]) best[arm] = each;
    }
    printf("BENCH %-6s %-9s lifted %6.1f ns, native %6.1f ns, speedup %.2fx\n", label,
           kind == STILL ? "declined" : kind_name[kind],
           best[1] - best[0], best[2] - best[0], (best[1] - best[0]) / (best[2] - best[0]));
}

int main(int argc, char** argv)
{
    const uint32_t cases = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 0) : 60000u;
    const uint64_t host = read_fpcr(), rtz = (host & ~0x9f02ull) | 0xc00000ull;
    for (uint32_t i = 0; i < SPU_LS_SIZE; ++i) ls_init[i] = (uint8_t)rnd();

    uint32_t native_a[KINDS] = {0}, native_b[KINDS] = {0};
    for (uint32_t i = 0; i < cases; ++i) {
        const kind_t kind = (kind_t)(i % KINDS);
        /* The guard accepts RTZ with FZ, as the SPU flushes tiny results too. */
        const uint64_t mode = i / KINDS % 8 ? rtz : rtz | FZ;
        check(mode, i, kind, FN(1CA70), 0, native_a);
        check(mode, i, kind, FN(1D008), 0, native_b);
        check(mode, i, kind, FN(1CA70), 1, NULL);
    }
    printf("PASS %u cases (1CA70, 1D008 and the 1CA70..1D198 chain): local store, context, trampoline, FPCR\n", cases * 3);
    for (unsigned k = 0; k < KINDS; ++k)
        printf("  native completed %-13s 1CA70 %5.1f%%  1D008 %5.1f%%\n", kind_name[k],
               100.0 * native_a[k] / (cases / KINDS), 100.0 * native_b[k] / (cases / KINDS));
    /* The comparison above means nothing if the native bodies always decline. */
    assert(native_a[PHYSICAL] > cases / KINDS * 9 / 10 && native_b[PHYSICAL] > cases / KINDS * 9 / 10);

    check_declines(rtz, FN(1CA70));
    check_declines(rtz, FN(1D008));
    puts("PASS 36 single bad control words and 4 non-RTZ host modes per body: declined, complete state untouched");

    bench(rtz, PHYSICAL, FN(1CA70), "1CA70");
    bench(rtz, PHYSICAL, FN(1D008), "1D008");
    bench(rtz, STILL, FN(1CA70), "1CA70");
    bench(rtz, STILL, FN(1D008), "1D008");
    write_fpcr(host);
    return 0;
}
