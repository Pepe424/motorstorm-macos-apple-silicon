#include <TargetConditionals.h>
#include "fifo_prelude.inc"
#include "vm_watch.h"
#include "rsx_commands.h"

#include <array>
#include <cassert>
#include <chrono>
#include <vector>

constexpr uint32_t fifo_ctx = 0x11000, input = 0x14000, output = 0x18000, refill = 0x19000;
constexpr uint32_t callback = 0x1B000, put = 0x22000, memory_size = 0x40000;
alignas(16) static std::array<uint8_t, memory_size> memory;
uint8_t* vm_base = memory.data();
uint32_t ppu_vm_size = memory_size;
uint32_t ppu_hle_inject_base = put - 0x2000;
int vm_inline_ok = 1, vm_inline_st_ok = 1;
uint32_t g_barrier_sync_watch, g_null_sweep_hi;
static unsigned char reserved[memory_size / 1024];
const unsigned char* g_spu_coh_bits = reserved;
static bool watching, refill_ok;

struct Event {
    char kind;
    uint32_t ea;
    uint64_t value;
    bool operator==(const Event&) const = default;
};
static std::vector<Event> events;

static inline void event(char kind, uint32_t ea, uint64_t value)
{
#ifndef FIFO_BENCH
    events.push_back({kind, ea, value});
#endif
}

static void sync_read(uint32_t ea, uint32_t size) { event('d', ea, size); }

#ifndef FIFO_BENCH
static bool pack_push_locked;

static void pack_push_lock()
{
    ps3_gpu_push_lock();
    pack_push_locked = true;
}

static void pack_push_unlock()
{
    ps3_gpu_push_unlock();
    pack_push_locked = false;
}

static void record_loop_exit(const ppu_context* ctx)
{
    for (unsigned reg : {0, 4, 6, 7, 8, 9, 10, 11}) event('g', reg, ctx->gpr[reg]);
    event('t', 0, ctx->ctr);
}
#endif

template<class T> static T read_be(uint32_t ea)
{
    T word = 0;
    for (unsigned i = 0; i < sizeof(T); i++)
        word = (word << 8) | (ea + i < memory.size() ? memory[ea + i] : 0);
    return word;
}

template<class T> static void write_be(uint32_t ea, T value)
{
    for (unsigned i = 0; i < sizeof(T); i++)
        if (ea + i < memory.size()) memory[ea + i] = value >> (8 * (sizeof(T) - 1 - i));
}

extern "C" int vm_watch_active() { return watching; }
extern "C" void ps3_ms(const char*) {}
extern "C" unsigned long long ps3_ms_now() { return 0; }
extern "C" uint32_t gcm_io_offset_to_ea(uint32_t) { return 0; }

template<class T> static T fixture_load(uint32_t ea)
{
    ps3_gpu_read_sync(ea, sizeof(T));
    const T value = read_be<T>(ea);
    event('r', ea, value);
    return value;
}

template<class T> static void fixture_store(uint32_t ea, T value)
{
    const unsigned flags = ps3_gpu_write_flags(ea, ea + sizeof(T) - 1);
    if (flags & PS3_GPU_PUSH_PAGE) ps3_gpu_push_lock();
    if (flags) ps3_gpu_sync_invalidate(ea, sizeof(T));
    write_be(ea, value);
    if (flags & PS3_GPU_PUSH_PAGE) ps3_gpu_push_unlock();
    event(ea == put ? 'p' : 'w', ea, value);
    if (ea == fifo_ctx + 8 && value >= output && value <= refill + 0x1000) {
        const uint32_t begin = read_be<uint32_t>(fifo_ctx);
        uint64_t bytes = 0;
        for (uint32_t pos = begin; pos < value; ++pos) bytes = bytes * 131 + memory[pos];
        event('c', ea, bytes);
    }
}

extern "C" uint32_t (vm_read32)(uint64_t ea) { return fixture_load<uint32_t>(ea); }
extern "C" uint64_t (vm_read64)(uint64_t ea) { return fixture_load<uint64_t>(ea); }
extern "C" void (vm_write32)(uint64_t ea, uint32_t data)
{
#ifndef FIFO_BENCH
    // Either header store can encounter a late reservation and take a stripe.
    assert(!pack_push_locked);
#endif
    fixture_store(ea, data);
}
extern "C" void (vm_write64)(uint64_t ea, uint64_t data) { fixture_store(ea, data); }
extern "C" void fifo_rsx_guest_write32(uint32_t, uint32_t) { assert(false); }

extern "C" void ps3_indirect_call(ppu_context* ctx)
{
    event('f', ctx->gpr[3], ctx->gpr[4]);
    if (refill_ok) {
        fixture_store(fifo_ctx, refill);
        fixture_store(fifo_ctx + 4, refill + 0x1000);
        fixture_store(fifo_ctx + 8, refill);
    }
    ctx->gpr[3] = !refill_ok;
}

#ifndef FIFO_BENCH
#undef vm_read32
#undef vm_read64
#undef vm_write32
#undef vm_write64
#define vm_read32(a) (vm_read32)(a)
#define vm_read64(a) (vm_read64)(a)
#define vm_write32(a, v) (vm_write32)(a, v)
#define vm_write64(a, v) (vm_write64)(a, v)
#endif

#ifndef FIFO_BENCH
#define ps3_gpu_push_lock pack_push_lock
#define ps3_gpu_push_unlock pack_push_unlock
#endif
#include "ppu_fifo_pack.h"
#undef ps3_gpu_push_lock
#undef ps3_gpu_push_unlock
void reference_00D2F680(ppu_context*);
void reference_00D2F838(ppu_context*);
void candidate_00D2F680(ppu_context*);
void candidate_00D2F838(ppu_context*);
#include "reference.inc"
#define func_00D28B48 candidate_00D28B48
#include "candidate.inc"
#undef func_00D28B48

struct Fixture {
    uint32_t count = 8, index = 7, src = input, dst = output, context = fifo_ctx;
    uint32_t room = 0x1000, begin = 0, bulk = 1;
    uint32_t barrier_watch = 0, null_sweep_hi = 0;
    uint64_t thread = 1, lr = 0x00D1F054;
    unsigned dirty = 0, push = 0, coherent = 0;
    bool watch = false, store_watch = false, short_mapping = false, refill_success = false;
};

static const uint32_t bits[] = {
    0x7FC12345, 0x7F812345, 0xFFC12345, 0x80000000, 0x7F800000, 0xFF800000, 0x01020304
};

static ppu_context prepare(const Fixture& f)
{
    memory.fill(0xA5);
    events.clear();
    memset(ps3_gpu_dirty_pages, 0, 1u << 20);
    memset(reserved, 0, sizeof(reserved));
    watching = f.watch;
    g_barrier_sync_watch = f.barrier_watch;
    g_null_sweep_hi = f.null_sweep_hi;
    ps3_gpu_sync_set_handler(sync_read);
    vm_inline_st_ok = !f.store_watch;
    ppu_vm_size = f.short_mapping ? f.dst + 0x40 : memory_size;
    refill_ok = f.refill_success;
    for (uint32_t i = 0; i < f.count * 4; i++)
        write_be(f.src + 4 * i, bits[i % std::size(bits)] ^ (i << 2));
    write_be(f.context, f.begin ? f.begin : f.dst);
    write_be(f.context + 4, f.dst + f.room);
    write_be(f.context + 8, f.dst);
    write_be(f.context + 12, callback);
    write_be(callback, 0x1234u);
    write_be(callback + 4, 0x4567u);
    if (f.dirty) ps3_gpu_sync_mark(f.dirty, 0x80, f.dirty == f.src ? PS3_GPU_SYNC_DEMAND : PS3_GPU_SYNC_AT_PRESENT);
    if (f.push) assert(ps3_gpu_push_track(f.push, 0x88, 1));
    if (f.coherent) reserved[f.coherent >> 10] = 1u << ((f.coherent >> 7) & 7);
    ppu_context ctx{};
    for (unsigned i = 0; i < 32; ++i) ctx.gpr[i] = 0xFEDCBA9876543200ull + i;
    ctx.gpr[1] = 0x30000;
    ctx.gpr[3] = f.context;
    ctx.gpr[4] = f.index;
    ctx.gpr[5] = f.count;
    ctx.gpr[6] = f.src;
    ctx.lr = f.lr;
    ctx.thread_id = f.thread;
    ctx.cr = 0x87654321;
    ctx.xer = f.index & 1 ? 0x80000000 : 0;
    ctx.reserve_addr = 0x2214;
    ctx.reserve_valid = 1;
    return ctx;
}

static void decode(const Fixture& f, uint32_t dst)
{
    static rsx_state state;
    memset(&state, 0, sizeof(state));
    uint32_t vec = 0;
    while (vec < f.count) {
        const uint32_t n = f.count - vec >= 8 ? 8 : f.count - vec;
        const uint32_t header = read_be<uint32_t>(dst);
        const uint32_t count = header >> 18;
        if ((header & 0x1fff) != NV4097_SET_TRANSFORM_CONSTANT_LOAD || count != n * 4 + 1) {
            fprintf(stderr, "count=%u index=%u vec=%u dst=%x header=%08x\n", f.count, f.index, vec, dst, header);
            abort();
        }
        assert(rsx_process_vp_run(&state, header & 0x1fff, memory.data() + dst + 4, count));
        assert(state.transform_constant_load == f.index + vec);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t slot = f.index + vec + i;
            if (slot >= RSX_MAX_VERTEX_CONSTANTS) continue;
            for (unsigned lane = 0; lane < 4; ++lane) {
                uint32_t word;
                memcpy(&word, &state.vertex_constants[slot][lane], 4);
                assert(word == read_be<uint32_t>(f.src + 16 * (vec + i) + 4 * lane));
            }
        }
        dst += 8 + n * 16;
        vec += n;
    }
}

static void run(const Fixture& f, bool check_decode = false)
{
    auto ref = prepare(f);
    const auto epoch = ps3_gpu_push_store_epoch();
    reference_00D2F680(&ref);
    const bool reference_refill = ref.trampoline_fn != nullptr;
    DRAIN_TRAMPOLINE(&ref);
    const auto reference_memory = memory;
    const auto reference_events = events;
    const auto reference_dirty = ps3_gpu_sync_dirty_word(f.dirty);
    const auto reference_epoch = ps3_gpu_push_store_epoch() - epoch;
    if (f.push) assert(ps3_gpu_push_track(f.push, 0x88, 0));

    auto candidate = prepare(f);
    const auto candidate_epoch = ps3_gpu_push_store_epoch();
    candidate_00D2F680(&candidate);
    assert((candidate.trampoline_fn != nullptr) == reference_refill);
    if (reference_refill) assert(candidate.trampoline_fn == (void(*)(void*))candidate_00D2F838);
    DRAIN_TRAMPOLINE(&candidate);
    assert(!candidate.trampoline_fn && memcmp(&ref, &candidate, sizeof(ref)) == 0);
    assert(memory == reference_memory);
    assert(ps3_gpu_sync_dirty_word(f.dirty) == reference_dirty);
    assert(ps3_gpu_push_store_epoch() - candidate_epoch == reference_epoch);
    if (f.push) assert(ps3_gpu_push_track(f.push, 0x88, 0));

    const uint32_t dst = f.refill_success ? refill : f.dst;
    std::vector<Event> expected;
    unsigned elided = 0;
    for (const Event& e : reference_events) {
        bool payload = false;
        for (uint32_t i = 0; i < f.bulk; ++i) {
            payload |= (e.kind == 'r' && e.ea - (f.src + 0x80 * i) < 0x80) ||
                       (e.kind == 'w' && e.ea - (dst + 0x88 * i + 8) < 0x80);
        }
        if (payload) ++elided;
        else expected.push_back(e);
    }
#ifndef FIFO_BENCH
    assert(elided == f.bulk * 64 && events == expected);
#endif
    if (check_decode) decode(f, dst);
}

#ifdef FIFO_BENCH
using Pack = void(*)(ppu_context*);

__attribute__((noinline)) static double measure(Pack pack, unsigned count, unsigned repeats)
{
    const auto seed = prepare({.count = count});
    const auto start = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < repeats; ++i) {
        auto ctx = seed;
        pack(&ctx);
        const uint32_t cursor = __builtin_bswap32(output);
        __atomic_store_n((uint32_t*)(vm_base + fifo_ctx + 8), cursor, __ATOMIC_RELAXED);
    }
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / repeats;
}
#endif

int main(int argc, char**)
{
    if (argc > 1) {
        run({.count = 8, .bulk = 0}, true);
        puts("PASS FIFO disabled fallback");
        return 0;
    }
#ifdef FIFO_BENCH
    for (unsigned count : {8, 16, 32, 64, 128}) {
        run({.count = count, .bulk = count / 8}, true);
        const unsigned repeats = 4800000 / (count / 8);
        measure(reference_00D2F680, count, repeats / 4);
        measure(candidate_00D2F680, count, repeats / 4);
        printf("%3u vec4  A/B/A/B ns/packet (ns/vec4):", count);
        for (Pack pack : {reference_00D2F680, candidate_00D2F680, reference_00D2F680, candidate_00D2F680}) {
            const double ns = measure(pack, count, repeats);
            printf(" %.2f (%.2f)", ns / (count / 8), ns / count);
        }
        putchar('\n');
    }
#else
    unsigned cases = 0;
    for (uint32_t count = 0; count <= 17; ++count) {
        // The lifted capacity calculation also retains the initial low r11 bits.
        const uint32_t bytes = 16 * count + 8 * (count / 8 + 1) + 3;
        for (uint32_t index : {0u, (unsigned)RSX_MAX_VERTEX_CONSTANTS - 1, ~7u}) {
            run({.count = count, .index = index, .room = bytes, .bulk = count / 8}, true);
            cases++;
        }
    }
    const Fixture fallback[] = {
        {.room = 0x84, .bulk = 0},
        {.src = output + 12, .bulk = 0},
        {.src = output + 0x100, .bulk = 0},
        {.src = input + 1, .bulk = 0},
        {.dst = output + 2, .bulk = 0},
        {.src = input + 0xFC0, .bulk = 0},
        {.dst = output + 0xF80, .bulk = 0},
        {.src = 0xFFFFFFC0, .bulk = 0},
        {.dst = 0xFFFFFFC0, .room = 0x100, .bulk = 0},
        {.src = fifo_ctx, .bulk = 0},
        {.dst = fifo_ctx + 4, .bulk = 0},
        {.dst = put - 8, .bulk = 0},
        {.src = put, .bulk = 0},
        {.dst = 0xE0000000, .bulk = 0},
        {.begin = output + 4, .bulk = 0},
        {.bulk = 0, .thread = 2},
        {.bulk = 0, .lr = 0x123456},
        {.bulk = 0, .dirty = input},
        {.bulk = 0, .dirty = output},
        {.bulk = 0, .dirty = fifo_ctx},
        {.bulk = 0, .push = output},
        {.bulk = 0, .push = input},
        {.bulk = 0, .push = fifo_ctx},
        {.bulk = 0, .coherent = input},
        {.dst = output + 124, .bulk = 0, .coherent = output},
        {.dst = output + 124, .bulk = 0, .coherent = output + 128},
        {.dst = output + 124, .bulk = 0, .coherent = output + 256},
        {.bulk = 0, .watch = true},
        {.bulk = 0, .store_watch = true},
        {.bulk = 0, .barrier_watch = output},
        {.bulk = 0, .null_sweep_hi = output},
        {.bulk = 0, .short_mapping = true},
    };
    for (const auto& fixture : fallback) run(fixture);
    run({.count = 16, .src = input + 0xF40}, true);
    run({.count = 16, .dst = output + 0xF60}, true);
    run({.count = 17, .room = 4, .bulk = 2, .refill_success = true}, true);
    printf("PASS %zu differential FIFO fixtures\n", cases + std::size(fallback) + 3);

    // The lift loads r7 from a 32-bit cursor, so test full-width EAs at hook entry.
    for (unsigned reg : {3, 6, 7}) {
        auto ctx = prepare({});
        ctx.gpr[7] = output;
        ctx.gpr[reg] |= 1ull << 32;
        const auto initial = ctx;
        const auto initial_memory = memory;
        assert(!ms_fifo_pack(&ctx, ppu_mm_take()));
        assert(memcmp(&ctx, &initial, sizeof(ctx)) == 0);
        assert(memory == initial_memory && events.empty());
    }
    puts("PASS 3 full-width FIFO address rejections");
#endif
}
