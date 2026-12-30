#include "spu_helpers.h"
#include "spu_neon_leaves.h"
#include "spu_float_scope.h"

#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>

SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
void spu_drain_call(spu_context* ctx, uint32_t ret) { ctx->pc = ret; }
void spu_indirect_branch(spu_context* ctx) { ctx->steps += ctx->pc; }
void spu_img_restore(spu_context* ctx, int32_t saved) { ctx->image_id = saved; }

struct Coverage {
    unsigned attempts, commits;
};
template<unsigned Pc> static Coverage coverage;

template<unsigned Pc, int (*Call)(spu_context*)>
static inline int checked(spu_context* ctx)
{
    const int ok = Call(ctx);
#ifndef LEAVES_BENCH
    ++coverage<Pc>.attempts;
    coverage<Pc>.commits += ok;
#endif
    return ok;
}

#include "leaves.inc"

constexpr uint32_t edges[] = {
    0, 0x80000000, 1, 0x80000001, 0x007fffff, 0x807fffff, 0x00800000, 0x80800000,
    0x7f7fffff, 0xff7fffff, 0x7f800000, 0xff800000, 0x7fc00000, 0x7f800001,
    0x7fffffff, 0xffffffff, 0x4effffff, 0xcf000000, 0x3f800000, 0xbf800000,
};

static uint32_t random_word()
{
    static uint32_t state = 0x51b8144e;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

static uint32_t bits(unsigned kind)
{
    const uint32_t random = random_word();
    if (kind == 2 && !(random & 3))
        return edges[(random >> 2) % std::size(edges)];
    if (kind == 3)
        return random;
    return (random & 0x807fffff) | ((124 + ((random >> 24) & 7)) << 23);
}

static void reset(spu_context& ctx, unsigned pc, unsigned i)
{
    const unsigned kind = i & 3;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ls = ctx.ls_store;
    ctx.pc = pc;
    for (auto& reg : ctx.gpr)
        for (auto& word : reg._u32) word = bits(kind);

    // Keep synthesized inputs finite in common cases. Adversarial cases mix
    // arbitrary control, address, and FP bits, including LS-end aliases.
    for (uint32_t at = 0; at < SPU_LS_SIZE; at += 16) {
        u128 v;
        for (auto& word : v._u32) word = bits(kind);
        spu_ls_write128(&ctx, at, v);
    }
    if (pc == 0x16320) {
        constexpr unsigned counts[] = {0, 1, 2, 7, 8, 63, 64, 255, 256, 16383, 16384, 16385};
        const bool wrap32 = (i & 16) != 0;
        const unsigned count = wrap32 ? counts[1 + (i % (std::size(counts) - 1))]
                                      : counts[i % std::size(counts)];
        const uint32_t start = wrap32 ? (0xfffffff0u | (i & 15)) : (random_word() & SPU_LS_MASK);
        const uint32_t slop = (!wrap32 && (i & 32)) ? (i & 15) : 0;
        ctx.gpr[3]._u32[0] = start;
        ctx.gpr[4]._u32[0] = (!wrap32 && count == 0 && (i & 32))
                                 ? (start - (random_word() % (start + 1)))
                                 : (start + count * 16 + slop);
        ctx.gpr[126]._u32[0] = 0x3fff0u + (i & 15) - start;
        if (i & 1) ctx.gpr[5] = spu_il(0);
    } else if (pc == 0x144e4) {
        ctx.gpr[87]._u32[0] = (i & 16) ? 0x3fffbu : 0x2000u;
        ctx.gpr[98]._s32[0] = 100;
        ctx.gpr[96]._u32[0] = 0;
        ctx.gpr[93] = spu_il(0);
        spu_ls_write128(&ctx, ctx.gpr[87]._u32[0] + 0x11f0, spu_il(100 + (i & 1) * 2));
        spu_ls_write128(&ctx, 0x21080, spu_ila(0x10203));
        const u128 select(0x0405060700010203ull, 0x0c0d0e0f08090a0bull);
        if (kind < 2)
            for (unsigned r : {103, 105, 106, 107, 108, 113}) ctx.gpr[r] = select;
    } else {
        const uint32_t flag = (i & 16) ? 0x3fffb : 0x4000;
        ctx.gpr[82]._u32[0] = flag - ctx.gpr[84]._u32[0];
        spu_ls_write128(&ctx, flag, spu_il((i & 63) ? -1 : 0));
        if (kind < 2) {
            ctx.gpr[94] = u128(0x0001020304050607ull, 0x08090a0b1c1d1e1full);
            ctx.gpr[95] = u128(0x0405060708090a0bull, 0x000102030c0d0e0full);
            ctx.gpr[96] = u128(0x08090a0b00010203ull, 0x040506070c0d0e0full);
            ctx.gpr[97] = spu_splat_u32(0x3f800000u);
            ctx.gpr[100] = spu_ila(0x10203);
            ctx.gpr[104] = spu_splat_u32(0x3f000000u);
            ctx.gpr[105] = spu_ila(0x10203);
            spu_ls_write128(&ctx, 0x16580, spu_il(0));
        }
    }
}

struct Leaf {
    unsigned pc;
    void (*lifted)(spu_context*);
    void (*hooked)(spu_context*);
    Coverage& hits;
};

static Leaf leaves[] = {
    {0x144e4, lifted_144E4, hooked_144E4, coverage<0x144e4>},
    {0x51b8, lifted_51B8, hooked_51B8, coverage<0x51b8>},
    {0x16320, lifted_16320, hooked_16320, coverage<0x16320>},
};

#ifndef LEAVES_BENCH
static void compare(Leaf& leaf, bool enabled)
{
    static spu_context a, b;
    constexpr unsigned cases = 2048;
    for (unsigned i = 0; i < cases; ++i) {
        reset(a, leaf.pc, i);
        memcpy(&b, &a, sizeof(b));
        b.ls = b.ls_store;
        const uint64_t fpcr = ms_rtz_enter();
        if (i & 4) ms_rtz_leave(fpcr | 0x1c00000); // also exercise host FZ
        if (i & 8) ms_rtz_leave(fpcr);             // arithmetic must use the lift
        g_spu_trampoline_fn = nullptr;
        leaf.lifted(&a);
        const auto target = g_spu_trampoline_fn;
        g_spu_trampoline_fn = nullptr;
        leaf.hooked(&b);
        ms_rtz_leave(fpcr);
        b.ls = a.ls;
        if (target != g_spu_trampoline_fn || memcmp(&a, &b, sizeof a)) {
            fprintf(stderr, "%X differs in case %u\n", leaf.pc, i);
            abort();
        }
    }
    assert(enabled ? (leaf.hits.commits > 0 && leaf.hits.attempts > leaf.hits.commits)
                   : leaf.hits.attempts == 0);
    printf("%X: %u exact contexts, %u/%u native commits\n",
           leaf.pc, cases, leaf.hits.commits, leaf.hits.attempts);
}
#else
static void benchmark(Leaf& leaf)
{
    using Clock = std::chrono::steady_clock;
    static std::array<spu_context, 32> states;
    static std::array<spu_context, states.size()> seeds;
    for (unsigned i = 0; i < seeds.size(); ++i) {
        reset(seeds[i], leaf.pc, 1 + 16 * i);
        if (leaf.pc == 0x16320) {
            seeds[i].gpr[3]._u32[0] = 0;
            seeds[i].gpr[4]._u32[0] = 1024;
            if (i & 1) seeds[i].gpr[5] = spu_ila(0x10203);
        }
    }
    double time = 0;
    constexpr unsigned rounds = 250;
    for (unsigned round = 0; round <= rounds; ++round) {
        for (unsigned i = 0; i < states.size(); ++i) {
            memcpy(&states[i], &seeds[i], sizeof(spu_context));
            states[i].ls = states[i].ls_store;
        }
        const uint64_t fpcr = ms_rtz_enter();
        const auto start = Clock::now();
        for (auto& state : states) leaf.hooked(&state);
        const auto elapsed = Clock::now() - start;
        ms_rtz_leave(fpcr);
        if (round) time += std::chrono::duration<double, std::nano>(elapsed).count();
    }
    printf("%X %.2f\n", leaf.pc, time / (rounds * states.size()));
}
#endif

int main(int argc, char** argv)
{
    assert(argc == 2 && ms_spu_neon_leaves_enabled() == atoi(argv[1]));
    for (auto& leaf : leaves) {
#ifdef LEAVES_BENCH
        benchmark(leaf);
#else
        compare(leaf, atoi(argv[1]) != 0);
#endif
    }
}
