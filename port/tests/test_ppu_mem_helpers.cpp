// The lifter's guest-memory helpers against the ones they replaced (#52 C1/C2),
// on the real guest_read_sync.c. Usage: test [equivalence|concurrency]
// With -DHOOK_FLAG_LOADS the helpers' page-flag loads call flag_loaded(), which
// lets the registration tests act between a check and the store it guards.
#include <atomic>
#include <cstdint>
#ifdef HOOK_FLAG_LOADS
static void flag_loaded(const volatile void* flag);
#define __atomic_load_n(p, order) ({ auto _hp = (p); auto _hv = __atomic_load_n(_hp, order); flag_loaded(_hp); _hv; })
#endif
#include "ppu_recomp.h"
#include "ppu_mem_reference.h"
#undef __atomic_load_n
#include "guest_read_sync.c"  // the vendor's; its static state is compared
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/mman.h>
#include <thread>
#include <vector>

#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

static unsigned char spu_bits[1u << 22];
static std::vector<uint64_t> events;   // out-of-line calls, handler calls, SPU notifications
enum { READ = 1, WRITE, HANDLER, NOTIFY };
static void event(unsigned kind, uint32_t ea, unsigned n) { events.push_back((uint64_t)kind << 40 | (uint64_t)n << 32 | ea); }
static bool reserved(uint32_t ea) { return g_spu_coh_bits && (g_spu_coh_bits[ea >> 10] >> ((ea >> 7) & 7) & 1); }

// The out-of-line functions: what ppu_loader.cpp's do for an ordinary address.
template<class T> static T slow_read(uint64_t a) {
    const uint32_t ea = (uint32_t)a; event(READ, ea, sizeof(T));
    ref_ps3_gpu_read_sync(ea, sizeof(T));
    T v; memcpy(&v, vm_base + ea, sizeof(T)); return v;
}
template<class T> static void slow_write(uint64_t a, T v) {
    const uint32_t ea = (uint32_t)a, last = ea + (uint32_t)sizeof(T) - 1u; event(WRITE, ea, sizeof(T));
    const unsigned flags = ref_ps3_gpu_write_flags(ea, last);
    if (flags & PS3_GPU_PUSH_PAGE) ps3_gpu_push_lock();
    memcpy(vm_base + ea, &v, sizeof(T));
    if (flags) ps3_gpu_sync_invalidate(ea, sizeof(T));
    if (flags & PS3_GPU_PUSH_PAGE) ps3_gpu_push_unlock();
    if (reserved(ea)) event(NOTIFY, ea & ~127u, 0);
    if ((ea ^ last) & ~127u && reserved(last)) event(NOTIFY, last & ~127u, 0);
}
extern "C" {
uint8_t* vm_base;
int vm_inline_ok = 1, vm_inline_st_ok = 1;
uint32_t ppu_vm_size, ppu_hle_inject_base = 0x20000000u, g_barrier_sync_watch, g_null_sweep_hi;
const unsigned char* g_spu_coh_bits;
uint8_t  vm_read8 (uint64_t a) { return slow_read<uint8_t>(a); }
uint16_t vm_read16(uint64_t a) { return __builtin_bswap16(slow_read<uint16_t>(a)); }
uint32_t vm_read32(uint64_t a) { return __builtin_bswap32(slow_read<uint32_t>(a)); }
uint64_t vm_read64(uint64_t a) { return __builtin_bswap64(slow_read<uint64_t>(a)); }
void vm_write8 (uint64_t a, uint8_t v)  { slow_write(a, v); }
void vm_write16(uint64_t a, uint16_t v) { slow_write(a, __builtin_bswap16(v)); }
void vm_write32(uint64_t a, uint32_t v) { slow_write(a, __builtin_bswap32(v)); }
void vm_write64(uint64_t a, uint64_t v) { slow_write(a, __builtin_bswap64(v)); }
}

// Publishes pending GPU bytes: a load that skips or misplaces the sync reads other
// data. Like the renderer, it serves a request only from a surface that covers all
// of it (cpu_sync_surface), here the bytes from surface_from up to surface_to.
static uint64_t surface_from, surface_to = 1ull << 32;
static void handler(uint32_t a, uint32_t n) {
    event(HANDLER, a, n);
    if (a < surface_from || (uint64_t)a + n > surface_to) return;
    const uint64_t from = std::max<uint64_t>(a & ~63u, surface_from);
    const uint64_t to = std::min<uint64_t>(((uint64_t)a + n + 63) & ~63ull, surface_to);
    for (uint64_t i = from; i < to; ++i) vm_base[i] = (uint8_t)(0xC0 ^ (i & 63) ^ (i >> 6));
    ps3_gpu_sync_mark((uint32_t)from, (uint32_t)(to - from), 0);
}

enum { WHOLE, FROM_HALF, TO_HALF };   // the surface: everything, or up to/from the middle of the vector
struct Setup { uint32_t page[2]; unsigned flags[2], lines, spu, diag, surface; };
struct Result { uint8_t mem[256], value[16]; uint64_t dirty[2], push[2]; uint32_t epoch; std::vector<uint64_t> events; };
static constexpr unsigned WIDTH[] = {1, 2, 4, 8, 16};

static Result run(bool ref, bool store, unsigned n, uint32_t ea, const Setup& s, const uint8_t* in) {
    const uint32_t from = (ea & ~63u) >= 64 ? (ea & ~63u) - 64 : 0;
    const uint32_t bytes = (uint32_t)std::min<uint64_t>(256, 0x100000000ull - from);
    for (uint32_t i = 0; i < bytes; ++i) vm_base[from + i] = (uint8_t)(i * 37 + 11);
    for (int i = 0; i < 2; ++i) {
        const uint32_t p = s.page[i];
        ps3_gpu_dirty_pages[p] = (unsigned char)s.flags[i];
        dirty_lines[p] = s.lines == 1 || s.lines == 2 || s.lines == 4 ? ~0ull : 0;
        deferred_lines[p] = s.lines == 2 ? ~0ull : 0;
        push_lines[p] = push_reserved[p] = s.lines >= 3 ? ~0ull : 0;
    }
    const uint64_t half = (ea & ~15u) + 8ull;
    surface_from = s.surface == FROM_HALF ? half : 0;
    surface_to = s.surface == TO_HALF ? half : 1ull << 32;
    events.clear();
    push_store_epoch = 0;
    const ppu_mm m = ppu_mm_take();
    const uint64_t a = 0x1234500000000ull | ea;   // only the low 32 bits are the address
    Result r{};
    uint16_t v16; uint32_t v32; uint64_t v64;
    memcpy(&v16, in, 2); memcpy(&v32, in, 4); memcpy(&v64, in, 8);
#define OP(name) (ref ? ref_##name : name)
    if (store) switch (n) {
        case 1: OP(vm_write8_mm)(&m, a, in[0]); break;
        case 2: OP(vm_write16_mm)(&m, a, v16); break;
        case 4: OP(vm_write32_mm)(&m, a, v32); break;
        case 8: OP(vm_write64_mm)(&m, a, v64); break;
        default: OP(vm_raw_st16)(a, in);
    } else switch (n) {
        case 1: r.value[0] = OP(vm_read8_mm)(&m, a); break;
        case 2: v16 = OP(vm_read16_mm)(&m, a); memcpy(r.value, &v16, 2); break;
        case 4: v32 = OP(vm_read32_mm)(&m, a); memcpy(r.value, &v32, 4); break;
        case 8: v64 = OP(vm_read64_mm)(&m, a); memcpy(r.value, &v64, 8); break;
        default: OP(vm_raw_ld16)(r.value, a);
    }
#undef OP
    CHECK(!push_lock, "push lock left held, ref=%d store=%d n=%u ea=%08x", ref, store, n, ea);
    memcpy(r.mem, vm_base + from, bytes);
    for (int i = 0; i < 2; ++i) {
        r.dirty[i] = dirty_lines[s.page[i]]; r.push[i] = push_lines[s.page[i]];
        CHECK(ps3_gpu_dirty_pages[s.page[i]] == s.flags[i], "page flags changed");
        ps3_gpu_dirty_pages[s.page[i]] = 0;
    }
    r.epoch = push_store_epoch;
    r.events = events;
    return r;
}

static uint64_t cases, unaligned_out_of_line, second_line_notified;
static void compare(uint32_t ea, const Setup& s) {
    // Signalling, quiet and negative NaNs, a denormal and -0: vectors are raw bits.
    static const uint32_t words[][4] = {{0x7FA00001u, 0xFFC12345u, 0x00000001u, 0x80000000u},
                                        {0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF01u}};
    uint8_t in[16]; memcpy(in, words[cases & 1], 16);
    for (unsigned n : WIDTH) for (int store = 0; store < 2; ++store) {
        if ((uint64_t)ea + n > 0x100000000ull || (n == 16 && ea & 15)) continue;   // lvx/stvx mask the address
        const Result a = run(true, store, n, ea, s, in);
        Result b = run(false, store, n, ea, s, in);
        ++cases;
#define SAME(what) CHECK(what, #what " store=%d n=%u ea=%08x flags=%u,%u lines=%u spu=%u diag=%u surface=%u", \
                         store, n, ea, s.flags[0], s.flags[1], s.lines, s.spu, s.diag, s.surface)
        SAME(!memcmp(a.mem, b.mem, sizeof a.mem));
        SAME(!memcmp(a.value, b.value, sizeof a.value));
        SAME(!memcmp(a.dirty, b.dirty, sizeof a.dirty));
        SAME(!memcmp(a.push, b.push, sizeof a.push));
        SAME(a.epoch == b.epoch);
        if (a.events != b.events) {
            // Only an unaligned access may differ: it now always goes out of line,
            // which also notifies an SPU that reserved the second line it touches.
            SAME((ea & (n - 1)) && a.events.empty());
            SAME(b.events[0] == ((uint64_t)(store ? WRITE : READ) << 40 | (uint64_t)n << 32 | ea));
            ++unaligned_out_of_line;
            if (b.events.size() > 1) {
                SAME(b.events.size() == 2 && store && b.events[1] == ((uint64_t)NOTIFY << 40 | ((ea + n - 1) & ~127u)));
                ++second_line_notified;
            }
        }
#undef SAME
    }
}

// A surface that ends inside the vector still publishes the half it covers.
static void partial_surface() {
    const uint8_t in[16] = {};
    ps3_gpu_sync_set_handler(handler);
    Setup s{}; s.page[0] = 0x40004; s.page[1] = 0x40005; s.flags[0] = PS3_GPU_DIRTY_PAGE; s.lines = 1;
    for (s.surface = FROM_HALF; s.surface <= TO_HALF; ++s.surface) {
        const Result r = run(false, false, 16, 0x40004000u, s, in);
        for (unsigned i = 0; i < 16; ++i) {
            const uint8_t old = (uint8_t)((64 + i) * 37 + 11), gpu = (uint8_t)(0xC0 ^ i);   // line 0x40004000 >> 6 is 0 mod 256
            const uint8_t want = (i < 8) == (s.surface == TO_HALF) ? gpu : old;
            CHECK(r.value[i] == want, "stale GPU half: surface covers the %s half, byte %u is %02x, not %02x",
                  s.surface == TO_HALF ? "low" : "high", i, r.value[i], want);
        }
    }
    puts("PASS partial surface: the covered half is synced");
}

static void equivalence() {
    std::vector<uint32_t> eas;
    // Page, 64 KiB, 64-byte and 128-byte line edges; the ends of the inline range; the gcm words.
    for (uint32_t edge : {0x40004000u, 0x40010000u, 0x40004040u, 0x40004080u, 0x10000u, 0x50000000u, 0xE0000000u,
                          0x20002000u, 0x20002008u})
        for (int o = -17; o <= 17; ++o) eas.push_back(edge + (uint32_t)o);
    for (uint32_t o = 0; o < 17; ++o) { eas.push_back(o); eas.push_back(0xE0040000u + o); eas.push_back(0xFFFFFFF0u + (o & 15)); }
    ps3_gpu_sync_set_handler(handler);
    for (uint32_t size : {0u, 0x50000000u}) {
        ppu_vm_size = size;
        for (uint32_t ea : eas) {
            Setup s{}; s.page[0] = ea >> 12; s.page[1] = (s.page[0] + 1) & 0xFFFFFu;
            for (unsigned f = 0; f < 64; ++f) for (s.lines = 0; s.lines < 5; ++s.lines) {
                s.flags[0] = f & 7; s.flags[1] = f >> 3;
                for (s.surface = WHOLE; s.surface <= TO_HALF; ++s.surface) compare(ea, s);
            }
            s.surface = WHOLE;
            s.lines = 4;
            for (unsigned f : {0u, 1u, 2u, 4u, 7u, 8u, 16u, 32u, 56u, 63u})
            for (s.spu = 0; s.spu < 5; ++s.spu) for (s.diag = 0; s.diag < 5; ++s.diag) {
                s.flags[0] = f & 7; s.flags[1] = f >> 3;
                const uint32_t line = ea >> 7, next = (line + 1) & 0x1FFFFFFu;
                g_spu_coh_bits = s.spu ? spu_bits : nullptr;   // 1: armed, nothing reserved here
                if (s.spu & 2) spu_bits[line >> 3] |= (unsigned char)(1u << (line & 7));
                if (s.spu > 2) spu_bits[next >> 3] |= (unsigned char)(1u << (next & 7));
                vm_inline_ok = s.diag != 1; vm_inline_st_ok = s.diag != 2;
                g_barrier_sync_watch = s.diag == 3 ? 0x40000000u : 0; g_null_sweep_hi = s.diag == 4;
                compare(ea, s);
                spu_bits[line >> 3] = spu_bits[next >> 3] = 0;
            }
            g_spu_coh_bits = nullptr; vm_inline_ok = vm_inline_st_ok = 1; g_barrier_sync_watch = g_null_sweep_hi = 0;
        }
    }
    CHECK(unaligned_out_of_line && second_line_notified, "expected differences never exercised");
    printf("PASS equivalence: %llu cases, 0 mismatches (%llu unaligned now out of line, %llu of them notify a second reserved line)\n",
           (unsigned long long)cases, (unsigned long long)unaligned_out_of_line, (unsigned long long)second_line_notified);
}

// Render thread: owns the first half of a page and keeps copying GPU bytes over
// the lines no guest store has revoked. Another thread registers and drops the
// second half, so the shared page's flags change throughout. The guest thread's
// stores must all survive, and a reader must never see a torn doubleword.
static constexpr uint32_t TARGET = 0x40020000u, HALF = 2048;
static void value(uint64_t* v, uint32_t k) { v[0] = (uint64_t)k << 32 | (uint32_t)~k; v[1] = (uint64_t)(uint32_t)~k << 32 | k; }
static void put(uint32_t ea, uint32_t k, int broken) {
    uint64_t v[2]; value(v, k);
    if (!broken) vm_raw_st16(ea, v);
    else if (broken == 1) memcpy(vm_base + ea, v, 16);                       // no page check
    else if (broken == 3) {                                                  // the high half goes before it
        memcpy(vm_base + ea + 8, v + 1, 8); VM_RAW_ST(uint64_t, ea, v[0]);
    }
    else for (int i = 0; i < 16; ++i) ((volatile uint8_t*)vm_base)[ea + i] = ((const uint8_t*)v)[i];
}
// The runtime's push lock is an unfair spinlock: back-to-back holders starve the guest.
static void gap() { std::this_thread::sleep_for(std::chrono::microseconds(1)); }
static void race(unsigned rounds, int broken, uint64_t* lost, uint64_t* torn, uint64_t* loads) {
    // GPU bytes satisfy the same hi == ~lo rule as the guest's.
    std::vector<uint32_t> gpu(HALF / 4);
    for (unsigned i = 0; i < gpu.size(); ++i) gpu[i] = i & 1 ? 0xEEEEEEEEu : 0x11111111u;
    ps3_gpu_dirty_pages[TARGET >> 12] = 0;
    for (uint32_t ea = 0; ea < HALF; ea += 16) memcpy(vm_base + TARGET + ea, gpu.data(), 16);
    std::atomic<bool> stop{false};
    std::atomic<unsigned> open{0}, stored{0};
    std::thread neighbour([&] { while (!stop) {
        CHECK(ps3_gpu_push_track(TARGET + HALF, HALF, 1), "neighbour registration");
        ps3_gpu_sync_mark(TARGET + HALF, HALF, PS3_GPU_SYNC_DEMAND);
        ps3_gpu_sync_mark(TARGET + HALF, HALF, 0);
        __atomic_fetch_and(&ps3_gpu_dirty_pages[TARGET >> 12], (unsigned char)~PS3_GPU_DIRTY_PAGE, __ATOMIC_RELEASE);
        ps3_gpu_push_track(TARGET + HALF, HALF, 0); gap(); } });
    std::thread reader([&] { while (!stop) for (uint32_t ea = 0; ea < HALF; ea += 16) {
        uint64_t v[2]; vm_raw_ld16(v, TARGET + ea); ++*loads;
        for (uint64_t h : v) *torn += (uint32_t)(h >> 32) != (uint32_t)~h; } });
    std::thread guest([&] { for (unsigned r = 1; r <= rounds; ++r) {
        while (open.load(std::memory_order_acquire) != r) {}
        for (uint32_t ea = 0; ea < HALF; ea += 16) put(TARGET + ea, r * 256 + ea / 16, broken);
        stored.store(r, std::memory_order_release); } });
    for (unsigned r = 1; r <= rounds; ++r) {
        CHECK(ps3_gpu_push_track(TARGET, HALF, 1), "registration");
        open.store(r, std::memory_order_release);
        bool last;
        do { last = stored.load(std::memory_order_acquire) == r;
             ps3_gpu_push_copy(TARGET, vm_base + TARGET, gpu.data(), HALF); gap(); } while (!last);
        for (uint32_t ea = 0; ea < HALF; ea += 16) {
            uint64_t v[2], want[2]; memcpy(v, vm_base + TARGET + ea, 16);
            value(want, r * 256 + ea / 16);
            *lost += v[0] != want[0] || v[1] != want[1];
        }
        ps3_gpu_push_track(TARGET, HALF, 0);
    }
    stop = true; guest.join(); reader.join(); neighbour.join();
    CHECK(!push_lock, "push lock left held");
}
static void concurrency() {
    uint64_t lost = 0, torn = 0, loads = 0;
    const unsigned rounds = 50000;
    race(rounds, 0, &lost, &torn, &loads);
    CHECK(!lost && !torn, "%llu lost stores, %llu torn doublewords", (unsigned long long)lost, (unsigned long long)torn);
    printf("PASS concurrency: %u stores, %llu concurrent loads, 0 lost, 0 torn\n", rounds * (HALF / 16), (unsigned long long)loads);
    // The test must see both failures when they are really there.
    uint64_t control_lost = 0, control_half = 0, control_torn = 0;
    race(200, 1, &control_lost, &torn, &loads);
    race(2000, 3, &control_half, &torn, &loads);
    race(2000, 2, &lost, &control_torn, &loads);
    CHECK(control_lost && control_half && control_torn, "controls not detected: lost %llu, high half %llu, torn %llu",
          (unsigned long long)control_lost, (unsigned long long)control_half, (unsigned long long)control_torn);
    printf("PASS controls: unchecked store loses %llu, early high half loses %llu, byte store tears %llu\n",
           (unsigned long long)control_lost, (unsigned long long)control_half, (unsigned long long)control_torn);
}

#ifdef HOOK_FLAG_LOADS
// Registration of the store's own line between the page check and the store. The
// render thread then copies its snapshot over every line it still owns. Rule: a
// vector that had not landed when the line was registered must survive whole.
static constexpr uint32_t LINE = 0x40030000u;
static thread_local unsigned flag_loads;
static thread_local void (*on_flag_load)(unsigned nth);
static void flag_loaded(const volatile void* flag) {
    const uintptr_t at = (uintptr_t)flag - (uintptr_t)ps3_gpu_dirty_pages;
    if (at >= sizeof ps3_gpu_dirty_pages || !on_flag_load) return;
    on_flag_load(++flag_loads);
}
typedef void (*Store)(uint32_t ea, const uint64_t* v);
static void store_new(uint32_t ea, const uint64_t* v) { vm_raw_st16(ea, v); }
static void store_old(uint32_t ea, const uint64_t* v) { ref_vm_raw_st16(ea, v); }
static void store_one_check(uint32_t ea, const uint64_t* v) {   // C1 as first committed (2029062b)
    const int locked = vm_raw_store_begin(ea, 16);
    __atomic_store_n((uint64_t*)(vm_base + ea), v[0], __ATOMIC_RELAXED);
    __atomic_store_n((uint64_t*)(vm_base + ea + 8), v[1], __ATOMIC_RELAXED);
    vm_raw_store_end(locked);
}
static uint8_t gpu_line[64];
static uint64_t vec[2];
static unsigned register_at;
static bool registered, landed;

// Every position of the registration, one thread. Returns the vectors lost.
static unsigned window(const char* name, Store store) {
    unsigned positions = 0, lost = 0;
    value(vec, 0x1234567u);
    for (unsigned flags : {0u, (unsigned)PS3_GPU_DIRTY_PAGE, (unsigned)PS3_GPU_DEFERRED_PAGE, (unsigned)PS3_GPU_PUSH_PAGE})
    for (uint32_t ea = LINE; ea < LINE + 64; ea += 16) for (register_at = 1;; ++register_at) {
        memset(vm_base + LINE, 0, 64);
        ps3_gpu_dirty_pages[LINE >> 12] = (unsigned char)flags;
        registered = false; flag_loads = 0;
        static uint32_t at; at = ea;
        on_flag_load = [](unsigned nth) {
            if (nth != register_at || __atomic_load_n(&push_lock, __ATOMIC_RELAXED)) return;   // the lock excludes it
            landed = !memcmp(vm_base + at, vec, 16);
            registered = ps3_gpu_push_track(LINE, 64, 1);
        };
        store(ea, vec);
        on_flag_load = nullptr;
        const unsigned loads = flag_loads;
        ps3_gpu_push_copy(LINE, vm_base + LINE, gpu_line, 64);
        if (registered) {
            ++positions;
            unsigned kept = 0;
            for (unsigned i = 0; i < 16; ++i) kept += vm_base[ea + i] == ((uint8_t*)vec)[i];
            if (!landed && kept != 16) {
                if (!lost++) printf("%s: page flags %u, registered after check %u: %u of 16 bytes survive\n", name, flags, register_at, kept);
            }
        }
        ps3_gpu_push_track(LINE, 64, 0);
        ps3_gpu_dirty_pages[LINE >> 12] = 0;
        CHECK(!push_lock, "push lock left held");
        if (register_at >= loads) break;
    }
    CHECK(positions, "registration never placed");
    return lost;
}

// The same with real threads: random delays only spread the registration over the store.
static void delay(unsigned* seed, unsigned below_ns) {
    *seed = *seed * 1103515245u + 12345u;
    const auto until = std::chrono::steady_clock::now() + std::chrono::nanoseconds((*seed >> 16) % below_ns);
    while (std::chrono::steady_clock::now() < until) {}
}
static uint64_t registration_race(Store store, unsigned rounds, uint64_t* after) {
    std::atomic<unsigned> open{0}, done{0};
    uint64_t lost = 0; *after = 0;
    std::thread guest([&] {
        static thread_local unsigned seed; seed = 1;
        on_flag_load = [](unsigned nth) {
            if (nth <= 2) delay(&seed, 20000);
        };
        for (unsigned r = 1; r <= rounds; ++r) {
            while (open.load(std::memory_order_acquire) != r) {}
            flag_loads = 0;
            uint64_t v[2]; value(v, r); store(LINE + r % 4 * 16, v);
            done.store(r, std::memory_order_release);
        } });
    unsigned seed = 7;
    for (unsigned r = 1; r <= rounds; ++r) {
        const uint32_t ea = LINE + r % 4 * 16;
        uint64_t want[2]; value(want, r);
        open.store(r, std::memory_order_release);
        delay(&seed, 10000);
        CHECK(ps3_gpu_push_track(LINE, 64, 1), "registration");
        gap();
        const uint64_t* p = (const uint64_t*)(vm_base + ea);
        const bool late = __atomic_load_n(p, __ATOMIC_RELAXED) != want[0] && __atomic_load_n(p + 1, __ATOMIC_RELAXED) != want[1];
        while (done.load(std::memory_order_acquire) != r) {}
        ps3_gpu_push_copy(LINE, vm_base + LINE, gpu_line, 64);
        if (late) { ++*after; lost += memcmp(vm_base + ea, want, 16) != 0; }
        ps3_gpu_push_track(LINE, 64, 0);
    }
    guest.join();
    return lost;
}
static void registration() {
    memset(gpu_line, 0xEE, sizeof gpu_line);
    // The controls: both older forms are known to lose stores here.
    const unsigned old_lost = window("control ef8fb719", store_old), one_lost = window("control one check", store_one_check);
    CHECK(old_lost && one_lost, "controls not detected: %u, %u", old_lost, one_lost);
    uint64_t after, control_after;
    const uint64_t control = registration_race(store_one_check, 5000, &control_after);
    CHECK(control, "threaded control not detected in %llu late stores", (unsigned long long)control_after);
    const unsigned lost = window("vm_raw_st16", store_new);
    CHECK(!lost, "vm_raw_st16 loses %u vectors registered between check and store", lost);
    const uint64_t raced = registration_race(store_new, 100000, &after);
    CHECK(!raced && after, "vm_raw_st16 lost %llu of %llu stores that landed after registration",
          (unsigned long long)raced, (unsigned long long)after);
    printf("PASS registration: 0 of %llu late stores lost (controls: %u and %u positions, %llu of %llu late stores)\n",
           (unsigned long long)after, old_lost, one_lost, (unsigned long long)control, (unsigned long long)control_after);
}
#endif

int main(int argc, char** argv) {
    vm_base = (uint8_t*)mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    CHECK(vm_base != MAP_FAILED, "mmap");
    const std::string only = argc > 1 ? argv[1] : "";
#ifdef HOOK_FLAG_LOADS
    registration();
#else
    if (only.empty() || only == "surface") partial_surface();
    if (only.empty() || only == "equivalence") equivalence();
    if (only.empty() || only == "concurrency") concurrency();
#endif
}
