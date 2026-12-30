/* Replays one WWS job against the real SPU resolver, drain loop and channel
 * code. tools/test_spu_bi.py builds this once without bi fusion and once with
 * it, then compares the printed state of every trial.
 *
 * SPU_BI_WRAP_DRAIN builds the runtime drain loop with a hop limit, so both
 * builds can stop after the same number of guest hops. */
#include "spu_context.h"

extern uint32_t test_hop_limit;
void test_stop(spu_context* ctx) __attribute__((noreturn));

#ifdef SPU_BI_WRAP_DRAIN
static inline void test_hop(spu_context* ctx, void (*fn)(spu_context*))
{
    if (__builtin_expect(ctx->steps >= test_hop_limit, 0)) test_stop(ctx);
    spu_hop_release(ctx, fn);
}
static inline void test_tick(spu_context* ctx)
{
    if (ctx->steps >= test_hop_limit) test_stop(ctx);
}
#define spu_hop_release test_hop
#define yz_lockstep_tick test_tick
#include "spu_drain.c"
#else

#include "spu_interp.h"
#include <assert.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "../platform/win32_compat.h"

/* Services the replayed job never needs; a call would be a test bug. */
uint8_t* vm_base;
uint32_t g_barrier_sync_watch, g_spu_image_ls_start, g_spu_image_span, g_spu_image_src_ea,
         g_ydkj_real_spurs_ea, g_ydkj_real_taskid, g_ydkj_real_taskset_ea;
_Thread_local struct ppu_context* g_active_ctx;
const char* motorstorm_job_chain_dir(void) { return NULL; }
unsigned long long ps3_ms_now(void) { return 1; }
void ps3_gpu_spu_store(uint32_t ea, uint32_t size) { (void)ea; (void)size; }
void ps3_hle_register_ctx(uint32_t nid, const char* name, void* fn) { (void)nid; (void)name; (void)fn; }
void spurs_ef_set_from_spu(uint32_t ea, uint16_t bits) { (void)ea; (void)bits; abort(); }
uint64_t spurs_pm_build_context(uint8_t* a, uint32_t b, uint32_t c, uint32_t d, uint32_t e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; abort(); }
int spurs_poll_should_yield(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; return 0; }
void ydkj_wake_all_event_flags(void) { abort(); }
void SetLastError(DWORD e) { (void)e; }
LPVOID VirtualAlloc(LPVOID p, SIZE_T n, DWORD t, DWORD f) { (void)n; (void)t; (void)f; return p; }
SIZE_T VirtualQuery(LPCVOID p, PMEMORY_BASIC_INFORMATION m, SIZE_T n)
{ (void)p; memset(m, 0, n); m->State = MEM_COMMIT; return n; }

extern spu_lifted_fn (*g_spu_port_overlay_lookup)(const spu_context*, uint32_t);
void spu_wrch(spu_context* ctx, uint32_t channel, u128 value);
u128 spu_rdch(spu_context* ctx, uint32_t channel);
extern void spu_begin_image(int image);
extern void spu_register_function(uint32_t addr, spu_lifted_fn fn);
extern spu_lifted_fn spu_lookup(uint32_t addr, int image);
extern void spu_overlay_register_sig(const uint8_t sig[16], int image);
extern void MODULE_REGISTER(void);

enum { IMAGE = MODULE_IMAGE, RETURN_PC = 0x3F00, VECTOR = 0x100, ARENA = 0x10000000, ARENA_SIZE = 0x40000 };
enum { PLAIN, PENDING, PENDING_ENABLED, BAD_VECTOR, IRQ_SAVED, NO_POLICY, OTHER_OVERLAY, OTHER_HEADER,
       CODE_SPAN, TASK, TRACE_PC, FLOW_TRACE, SLOW_HOOKS, NO_BASE, MODES };

uint32_t test_hop_limit;
static uint64_t seed, log_hash;
static unsigned owner, fused_hops, interrupts, first_steps, first_pc, keep_pending, dma_commands, loops;
static jmp_buf stopped;
static spu_context* current;

static uint32_t random32(void)
{
    seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
    return (uint32_t)(seed >> 16);
}
static uint64_t hash(uint64_t h, const void* data, size_t size)
{
    const uint8_t* p = data;
    uint64_t v;
    for (; size >= 8; size -= 8, p += 8) { memcpy(&v, p, 8); h = (h ^ v) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; }
    while (size--) h = (h ^ *p++) * 0x100000001B3ull;
    return h;
}
void test_stop(spu_context* ctx) { (void)ctx; _longjmp(stopped, 1); }
void test_loop(spu_context* ctx) { if (__builtin_expect(++loops > 4096, 0)) test_stop(ctx); }
int ms_job_merge_test_enabled = 1;
int ms_job_merge_test_hop(spu_context* ctx)
{
    if (ctx->steps >= test_hop_limit) return 0;
    ++fused_hops;
    return 1;
}
/* The decrementer advances with guest progress, not host time. */
int test_clock(clockid_t id, struct timespec* t)
{ (void)id; t->tv_sec = 5; t->tv_nsec = current ? current->steps * 1000 : 0; return 0; }

/* Lifted channel writes: keep DMA inside the arena and log every command. */
void test_wrch(spu_context* ctx, uint32_t channel, u128 value)
{
    if (channel == SPU_WrOutMbox || channel == SPU_WrOutIntrMbox) {   /* nobody empties these either */
        log_hash = hash(log_hash, &value, sizeof value);
        return;
    }
    if (channel == MFC_EAL) value._u32[0] = ARENA + (value._u32[0] & (ARENA_SIZE / 2 - 1));
    if (channel == MFC_Size) value._u32[0] &= 0x3F8;
    if (channel == MFC_Cmd) {
        if (value._u32[0] & 4) {
            /* A list command: at most 7 elements, none of which stalls waiting
             * for a PPU that is not there, all inside the arena. */
            ctx->mfc_size &= 0x38;
            ctx->mfc_eal &= ~7u;
            for (uint32_t i = 0; i < ctx->mfc_size; i += 8) {
                uint8_t* e = ctx->ls + ((ctx->mfc_eal + i) & (SPU_LS_SIZE - 8));
                e[0] = 0;
                e[4] = ARENA >> 24; e[5] = 0;
            }
        }
        const uint32_t record[] = { value._u32[0], ctx->mfc_lsa, ctx->mfc_eah, ctx->mfc_eal,
                                    ctx->mfc_size, ctx->mfc_tag, ctx->steps, (uint32_t)ctx->pc };
        log_hash = hash(log_hash, record, sizeof record);
        ++dma_commands;
    }
    spu_wrch(ctx, channel, value);
}

/* Lifted channel reads: no PPU is there to fill the mailbox a job would block on. */
u128 test_rdch(spu_context* ctx, uint32_t channel)
{
    if (channel != SPU_RdInMbox) return spu_rdch(ctx, channel);
    const uint32_t record[] = { channel, ctx->steps, (uint32_t)ctx->pc };
    log_hash = hash(log_hash, record, sizeof record);
    return spu_make_preferred_u32(ctx->steps & 1);
}

/* Unlifted code: end the trial at the hand-off, random operands could spin there. */
uint32_t spu_interp_run_until(spu_context* ctx, uint32_t pc, uint32_t stop)
{
    const uint32_t record[] = { pc, stop, ctx->steps };
    log_hash = hash(log_hash, record, sizeof record);
    test_stop(ctx);
}

/* Policy code outside the module: return to the guest link register. */
static void leaf(spu_context* ctx)
{
    const uint32_t record[] = { (uint32_t)ctx->pc, ctx->gpr[0]._u32[0], ctx->steps };
    log_hash = hash(log_hash, record, sizeof record);
    ctx->pc = ctx->gpr[0]._u32[0] & SPU_LS_MASK & ~3u;
    g_spu_trampoline_fn = spu_indirect_branch;
}
static void handler(spu_context* ctx)
{
    const uint32_t from = ctx->srr0;
    if (!interrupts++) { first_steps = ctx->steps; first_pc = from; }
    log_hash = hash(log_hash, &from, sizeof from);
    for (int i = 60; i < 80; ++i) ctx->gpr[i]._u32[i & 3] ^= 0x5A5A0000u + i;   /* restored by iret */
    ctx->ls[0x200 + (interrupts & 63)] ^= (uint8_t)(from >> 2);
    ctx->pc = from;
    /* Half the trials return with interrupts off and the save still open. */
    ctx->int_enable = !keep_pending;
    if (!keep_pending) ctx->event_status = 0;
    g_spu_trampoline_fn = spu_indirect_branch;
}
/* Other images registered at the job's block addresses, one per residency
 * guard. Reaching one proves the resolver ran and picked the conflicting owner. */
#define OWNER_IMAGE(mode) (IMAGE + 1 + (mode) - OTHER_OVERLAY)
static void sentinel(spu_context* ctx, unsigned image_id)
{
    owner = image_id;
    first_pc = (uint32_t)ctx->pc;
    first_steps = ctx->steps;
    test_stop(ctx);
}
static void overlay_owner(spu_context* ctx) { sentinel(ctx, OWNER_IMAGE(OTHER_OVERLAY)); }
static void header_owner(spu_context* ctx) { sentinel(ctx, OWNER_IMAGE(OTHER_HEADER)); }
static void span_owner(spu_context* ctx) { sentinel(ctx, OWNER_IMAGE(CODE_SPAN)); }
static void task_owner(spu_context* ctx) { sentinel(ctx, OWNER_IMAGE(TASK)); }
static const spu_lifted_fn owners[] = { overlay_owner, header_owner, span_owner, task_owner };

static spu_lifted_fn overlay(const spu_context* ctx, uint32_t pc)
{ (void)ctx; return pc == VECTOR ? handler : leaf; }

static uint8_t *ls, *ls_seed, *arena_seed, image[0x20000];
static size_t image_size;
static const uint8_t code_marker[4] = { 0xC0, 0xDE, 0xC0, 0xDE };

static void store32(uint32_t at, uint32_t v)
{ v = __builtin_bswap32(v); memcpy(ls + at, &v, 4); }

static uint32_t operand(void)
{
    switch (random32() & 7) {
    case 0: return 0;
    case 1: return random32() & 63;
    case 2: return random32();
    case 3: return 0x3F000000u + (random32() & 0xFFFFFF);
    default: return 0x6000 + (random32() & 0x2FFF0);
    }
}
static void setup(spu_context* ctx, uint32_t entry, unsigned mode, unsigned trial)
{
    seed = 0x4f12569ab0ull + trial * 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < 8; ++i) random32();
    memcpy(ls, ls_seed, SPU_LS_SIZE);
    for (int i = 0; i < 256; ++i) store32(random32() & 0x3FFFC, operand());
    memcpy(ls + 0x4000, image, image_size);
    store32(0, mode == BAD_VECTOR ? 0 : 0x30000000u | (VECTOR >> 2) << 7);      /* bra VECTOR */
    store32(0x1320, mode == NO_BASE || mode == OTHER_OVERLAY ? 0 : 0x4000);
    memcpy(vm_base + ARENA, arena_seed, ARENA_SIZE);

    memset(ctx, 0, sizeof *ctx);
    ctx->ls = ls;
    ctx->status = SPU_STATUS_RUNNING;
    ctx->image_id = 900;
    ctx->policy_mode = mode != NO_POLICY;
    ctx->resident_ovl = IMAGE;
    for (int r = 0; r < 128; ++r)
        for (int w = 0; w < 4; ++w) ctx->gpr[r]._u32[w] = operand();
    if ((trial & 3) == 3)   /* equal operands, for blocks that compare two registers */
        for (int r = 0; r < 128; ++r) if (random32() & 1) memset(&ctx->gpr[r], 0, sizeof ctx->gpr[r]);
    ctx->gpr[0]._u32[0] = RETURN_PC;
    ctx->gpr[1]._u32[0] = 0x3E000;
    ctx->pc = entry;
    ctx->event_mask = 0x20;
    keep_pending = 0;
    if (mode == PENDING || mode == PENDING_ENABLED || mode == BAD_VECTOR) {
        ctx->event_status = 0x20;
        ctx->int_enable = mode == PENDING_ENABLED;
        keep_pending = random32() & 1;
    } else ctx->int_enable = random32() & 1;
    if (mode == IRQ_SAVED) {
        ctx->irq_saved = 1;
        ctx->irq_resume_pc = 0x4000 + (random32() % (uint32_t)image_size & ~3u);
        for (int r = 0; r < 128; ++r) ctx->irq_gpr[r]._u32[0] = operand();
    }
    /* The policy base is unset here, so the resolver keeps this overlay. */
    if (mode == OTHER_OVERLAY) ctx->resident_ovl = OWNER_IMAGE(mode);
    if (mode == OTHER_HEADER) ls[0x4000] ^= 0x10;
    if (mode == CODE_SPAN) {
        ctx->resident_code[random32() & 3] = (__typeof__(ctx->resident_code[0])){
            .image_id = OWNER_IMAGE(mode), .lsa = 0x4000, .size = (uint32_t)image_size };
    }
    if (mode == TASK) ctx->resident_task = OWNER_IMAGE(mode);
    if (mode == TRACE_PC) ctx->gpr[0]._u32[0] = 0x30A8;
    extern void* volatile g_pm_flow_ctx;
    extern int g_spu_hop_fast;
    g_pm_flow_ctx = mode == FLOW_TRACE ? ctx : NULL;
    g_spu_hop_fast = mode != SLOW_HOOKS;
    owner = fused_hops = interrupts = first_steps = first_pc = dma_commands = loops = 0;
    log_hash = 1;
}
static int execute(spu_context* ctx, unsigned hops, spu_lifted_fn start)
{
    current = ctx;
    alarm(10);
    test_hop_limit = hops;
    if (_setjmp(stopped)) return 1;
    g_spu_trampoline_fn = start;
    spu_drain_call(ctx, RETURN_PC);
    return 0;
}

static void report_hang(int sig)
{
    (void)sig;
    fprintf(stderr, "test hang: pc=%05X steps=%u limit=%u\n", (unsigned)current->pc, current->steps, test_hop_limit);
    _exit(3);
}

int main(int argc, char** argv)
{
    signal(SIGALRM, report_hang);
    assert(argc >= 4);
    FILE* f = fopen(argv[1], "rb");
    assert(f && (image_size = fread(image, 1, sizeof image, f)) > 64);
    fclose(f);
    assert(!memcmp(image + 0x20, code_marker, 4));
    vm_base = mmap(NULL, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    assert(vm_base != MAP_FAILED);
    assert(!posix_memalign((void**)&ls, 128, SPU_LS_SIZE + 128));
    ls_seed = malloc(SPU_LS_SIZE);
    arena_seed = malloc(ARENA_SIZE);
    seed = 0x1234567;
    for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) { uint32_t v = __builtin_bswap32(operand()); memcpy(ls_seed + i, &v, 4); }
    for (uint32_t i = 0; i < ARENA_SIZE; i += 4) { uint32_t v = __builtin_bswap32(operand()); memcpy(arena_seed + i, &v, 4); }

    g_spu_port_overlay_lookup = overlay;
    spu_begin_image(IMAGE);
    MODULE_REGISTER();
    spu_overlay_register_sig(image, IMAGE);

    static spu_context ctx;
    const unsigned trials = (unsigned)atoi(argv[2]);
    const int bench = !strcmp(argv[3], "bench");
    for (unsigned mode = OTHER_OVERLAY; !bench && mode <= TASK; ++mode) {
        spu_begin_image(OWNER_IMAGE(mode));
        for (int a = 4; a < argc; ++a)
            spu_register_function((uint32_t)strtoul(argv[a], NULL, 16), owners[mode - OTHER_OVERLAY]);
    }
    if (!bench) {
        uint8_t header[16];
        memcpy(header, image, sizeof header);
        header[0] ^= 0x10;
        spu_overlay_register_sig(header, OWNER_IMAGE(OTHER_HEADER));
    }
    for (int a = 4; a < argc; ++a) {
        const uint32_t entry = (uint32_t)strtoul(argv[a], NULL, 16);
        if (bench) {
            uint64_t ns = 0, steps = 0, ended = 0;
            for (unsigned t = 0; t < trials; ++t) {
                setup(&ctx, entry, PLAIN, t % 64);
                struct timespec b, e;
                clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
                ended += !execute(&ctx, 2000, spu_indirect_branch);
                clock_gettime(CLOCK_THREAD_CPUTIME_ID, &e);
                ns += (uint64_t)((e.tv_sec - b.tv_sec) * 1000000000ll + e.tv_nsec - b.tv_nsec);
                steps += ctx.steps;
            }
            printf("%X %llu %llu %llu\n", entry, (unsigned long long)ns,
                   (unsigned long long)steps, (unsigned long long)ended);
            continue;
        }
        for (unsigned mode = 0; mode < MODES; ++mode)
            for (unsigned t = 0; t < trials; ++t) {
                setup(&ctx, entry, mode, t + a * 1000u);
                const unsigned hops = 1 + random32() % (t & 1 ? 600 : 12);
                /* With a conflicting owner the resolver would never enter the job,
                 * so start in its block: the first bi is then the conflicting edge. */
                const int direct = mode >= OTHER_OVERLAY && mode <= TASK;
                if (direct) ctx.wws_overlay_sig_slot = 1;   /* as a resolved entry leaves it */
                const int stop = execute(&ctx, hops, direct ? spu_lookup(entry, IMAGE) : spu_indirect_branch);
                const uint32_t steps = ctx.steps, frame = ctx.irq_frame != NULL,
                               queued = ctx.trampoline_fn != NULL;
                /* Host addresses and host clocks are not guest state. */
                ctx.ls = NULL; ctx.irq_frame = NULL; ctx.trampoline_fn = NULL;
                ctx.mfc_cached_engine = NULL; ctx.ch_wait_cv = ctx.ch_wait_lock = NULL;
                printf("%X %u %u %d %u %u %u %016llx %016llx %016llx %016llx %u %u %X %u %u %u\n",
                       entry, mode, t, stop, steps, frame, queued,
                       (unsigned long long)hash(1, &ctx, sizeof ctx),
                       (unsigned long long)hash(1, ls, SPU_LS_SIZE),
                       (unsigned long long)log_hash,
                       (unsigned long long)hash(1, vm_base + ARENA, ARENA_SIZE),
                       owner, interrupts, first_pc, first_steps, dma_commands, fused_hops);
            }
    }
    return 0;
}
#endif
