/* Complete-state differential replay of the production block-fusion output. */
#include "spu_job_merge.h"
#include "spu_helpers.h"
#include <assert.h>
#include <stdio.h>
#include <time.h>

int g_spu_ls_watch_n, g_spu_hop_fast = 1;
void* volatile g_pm_flow_ctx;
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int ms_job_merge_test_enabled;
#ifdef MOTORSTORM_SPU_PIPELINE_TEST
unsigned ms_spu_pipeline_test_mask;
#endif
static unsigned remaining, fused_hops;
int ms_job_merge_test_hop(spu_context* ctx)
{
    (void)ctx;
    if (!remaining) return 0;
    --remaining;
    ++fused_hops;
    return 1;
}
void spu_ls_watch_slow(uint32_t lsa, int write, const uint8_t* p, uint32_t pc, uint32_t lr)
{ (void)lsa; (void)write; (void)p; (void)pc; (void)lr; }
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }

#include "job_merge.inc"

static uint64_t seed = 0x4f12569ab0ull;
static uint32_t random32(void)
{
    seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
    return (uint32_t)seed;
}
static uint64_t fpcr(void)
{ uint64_t r; __asm__ volatile("mrs %0, fpcr" : "=r"(r)); return r; }
static void set_fpcr(uint64_t value)
{ __asm__ volatile("msr fpcr, %0" :: "r"(value) : "memory"); }

static void run(spu_context* ctx, unsigned c, unsigned budget)
{
    remaining = budget;
    g_spu_trampoline_fn = NULL;
    cases[c].fn(ctx);
    while (g_spu_trampoline_fn) {
        void (*fn)(spu_context*) = g_spu_trampoline_fn;
        unsigned next = sizeof(cases)/sizeof(*cases);
        for (unsigned i = 0; i < sizeof(cases)/sizeof(*cases); i++)
            if (cases[i].fn == fn) { next = i; break; }
        if (next == sizeof(cases)/sizeof(*cases) || !ctx->policy_mode ||
            !spu_hop_release_ok(ctx) ||
            (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
            !remaining) return;
        --remaining;
        ++ctx->steps;
        g_spu_trampoline_fn = NULL;
        fn(ctx);
    }
}

#ifdef MOTORSTORM_SPU_PIPELINE_TEST
#include "spu_particle_obb.h"

static void check_particle_guards(spu_context* ctx)
{
    static const uint32_t edges[] = {
        0, 0x80000000u, 1, 0x007fffffu, 0x30800000u, 0x307fffffu,
        0x4e7fffffu, 0x4e800000u, 0xb0800000u, 0xce7fffffu,
        0xce800000u, 0x7f800000u, 0xffc00001u
    };
    for (unsigned i = 0; i < 65536; ++i) {
        uint32_t words[4];
        int xyz_nonzero = 1;
        for (unsigned lane = 0; lane < 4; ++lane) {
            words[lane] = i < 13 ? edges[(i + lane) % 13] : random32();
            if (lane < 3)
                xyz_nonzero &= words[lane] != 0 && ms_obb_in_range_u32(words[lane]);
        }
        const uint32x4_t v = vld1q_u32(words);
        uint32_t mask[4];
        vst1q_u32(mask, ms_obb_range_mask(v));
        for (unsigned lane = 0; lane < 4; ++lane)
            assert((mask[lane] != 0) == ms_obb_in_range_u32(words[lane]));
        assert(ms_obb_in_range_xyz_nonzero(v) == xyz_nonzero);
    }

    memset(ctx->ls, 0, SPU_LS_SIZE);
    ctx->pc = 0xa87c;
    ctx->policy_mode = 1;
    g_spu_hop_fast = 1;
    g_spu_trampoline_fn = NULL;
    const u128 zero = spu_splat_u32(0);
    const u128 one = spu_splat_u32(0x3f800000u);
    const u128 m0 = spu_make_preferred_u32(0x3f800000u);
    const u128 m1 = {._u32 = {0, 0x3f800000u, 0, 0}};
    const u128 m2 = {._u32 = {0, 0, 0x3f800000u, 0}};
    const u128 shuffle = {._u32 = {0x10111213u, 0x14151617u, 0x18191a1bu, 0x00010203u}};
    const uint64_t host = fpcr();
    set_fpcr((host & ~0x9f02ull) | 0xc00000ull);
    spu_ls_write32(ctx, 0x104, 0x1000);
    spu_ls_write32(ctx, 0x100 + 1780, 0x41a00000u);  /* dt = 20 */
    spu_ls_write128(ctx, 0x250, one);                 /* unit box */
    spu_ls_write32(ctx, 0x1000 + 100, 1);             /* first particle active */
    spu_ls_write128(ctx, 0x1000, spu_splat_u32(0x41200000u)); /* at (10,10,10) */
    spu_ls_write128(ctx, 0x1030, one);                /* moving away from the box */
    for (unsigned scenario = 0; scenario < 4; ++scenario) {
        if (scenario == 1) spu_ls_write128(ctx, 0x1000, spu_splat_u32(0xc1200000u));
        if (scenario == 2) spu_ls_write32(ctx, 0x1000, 0x80000000u);
        if (scenario == 3) spu_ls_write32(ctx, 0x1000 + 100, 0);
        const uint32_t skipped = ms_e12e10_a87c_fast_skip(ctx, zero,
            spu_splat_u32(0x100), spu_splat_u32(0x200),
            spu_splat_u32(4), spu_splat_u32(100), zero, spu_splat_u32(2),
            spu_splat_u32(0x3f800001u), zero, m1, m2, m0,
            spu_splat_u32(0x0c0d0e0fu), spu_splat_u32(0x08090a0bu),
            spu_splat_u32(0x04050607u), spu_splat_u32(0x00010203u), shuffle,
            spu_splat_u32(0x3f000000u), one);
        assert(skipped == (scenario == 0 || scenario == 3 ? 2u : 0u));
    }
    set_fpcr(host);
    puts("PASS A87C range masks and active miss, hit, unsupported and inactive paths");
}
#endif

int main(void)
{
    const unsigned count = sizeof(cases)/sizeof(*cases);
    spu_context *input = calloc(1, sizeof(*input)), *a = calloc(1, sizeof(*a)), *b = calloc(1, sizeof(*b));
    uint8_t *initial = malloc(SPU_LS_SIZE), *memory = malloc(SPU_LS_SIZE), *expected = malloc(SPU_LS_SIZE);
    assert(input && a && b && initial && memory && expected);
    g_spu_ls_probe = g_spu_smc_watch = 0;
#ifdef MOTORSTORM_SPU_PIPELINE_TEST
    input->ls = memory;
    check_particle_guards(input);
#endif
    const uint64_t host = fpcr();
    uint64_t checks = 0;
    for (unsigned trial = 0; trial < 24; trial++) {
        for (unsigned i = 0; i < SPU_LS_SIZE; i++)
            initial[i] = trial % 3 == 0 ? 0 : (uint8_t)random32();
        for (unsigned c = 0; c < count; c++) {
            memset(input, 0, sizeof(*input));
            input->ls = memory;
            input->pc = cases[c].pc;
            input->status = SPU_STATUS_RUNNING;
            input->policy_mode = trial % 8 != 1;
            input->image_id = 209;
            input->host_depth = trial % 2;
            input->drain_ret_pc = 0x3258;
            input->int_enable = trial % 8 == 2 || trial % 8 == 3;
            input->event_status = 1;
            input->event_mask = trial % 8 == 2 ? 1 : 2;
            g_spu_hop_fast = trial % 8 != 4;
            for (unsigned r = 0; r < 128; r++) for (unsigned l = 0; l < 4; l++) {
                uint32_t bits = random32();
                if (trial % 3 == 0) bits &= 0x3fu;
                if (trial % 3 == 1) bits = (bits & 0x807fffff) | ((120 + random32()%15) << 23);
                input->gpr[r]._u32[l] = bits;
            }
            memcpy(a, input, sizeof(*a)); memcpy(b, input, sizeof(*b));
            const uint64_t rounding = (host & ~0xc00000ull) | ((uint64_t)(trial % 4) << 22);
            const unsigned budget = trial % 3 == 0 ? 0 : trial % 3 == 1 ? 8 : 64;
            memcpy(memory, initial, SPU_LS_SIZE);
            g_pm_flow_ctx = trial % 8 == 5 ? a : NULL;
            ms_job_merge_test_enabled = 0;
#ifdef MOTORSTORM_SPU_PIPELINE_TEST
            ms_spu_pipeline_test_mask = 0;
#endif
            set_fpcr(rounding); run(a, c, budget);
            const uint64_t ref_fpcr = fpcr();
            void (*target)(spu_context*) = g_spu_trampoline_fn;
            memcpy(expected, memory, SPU_LS_SIZE);
            memcpy(memory, initial, SPU_LS_SIZE);
            g_pm_flow_ctx = trial % 8 == 5 ? b : NULL;
            ms_job_merge_test_enabled = 1;
#ifdef MOTORSTORM_SPU_PIPELINE_TEST
            ms_spu_pipeline_test_mask = 2;
#endif
            set_fpcr(rounding); run(b, c, budget);
            if (memcmp(a, b, sizeof(*a)) || memcmp(expected, memory, SPU_LS_SIZE) ||
                target != g_spu_trampoline_fn || fpcr() != ref_fpcr || fpcr() != rounding) {
                fprintf(stderr, "FAIL entry=%u pc=%x trial=%u steps=%llu/%llu pc=%x/%x\n",
                    c, cases[c].pc, trial, (unsigned long long)a->steps,
                    (unsigned long long)b->steps, (unsigned)a->pc, (unsigned)b->pc);
                return 1;
            }
            ++checks;
        }
    }
    set_fpcr(host);
    assert(fused_hops > count);
    printf("PASS %u entries, %llu complete context/LS/exit/FPCR comparisons, %u fused hops; "
           "four rounding modes, interrupt/diagnostic/non-policy fallbacks\n",
           count, (unsigned long long)checks, fused_hops);
    free(input); free(a); free(b); free(initial); free(memory); free(expected);
    return 0;
}
