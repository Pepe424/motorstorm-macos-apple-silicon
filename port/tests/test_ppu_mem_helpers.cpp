// The lifter's guest-memory helpers against the ones they replaced (#52 C1/C2),
// on the real guest_read_sync.c. Usage: test [surface|equivalence|concurrency]
// With -DTRACE every page-flag sample, payload access and tracker call of a helper
// goes through point(), which records it and can act as the render thread there.
#include <atomic>
#include <cstdint>
#ifdef TRACE
#include <cstring>
enum Kind { SAMPLE = 16, SAMPLED, LOAD, LOADED, STORE, STORED, DISPATCH, INVALIDATE, TAKE, GIVE };
static void point(Kind kind, uint32_t ea, unsigned n);
static void access(const volatile void* p, unsigned n, bool store, bool after);
#define __atomic_load_n(p, order) ({ auto _hp = (p); access(_hp, sizeof *_hp, false, false); \
    auto _hv = __atomic_load_n(_hp, order); access(_hp, sizeof *_hp, false, true); _hv; })
#define __atomic_store_n(p, v, order) ({ auto _hp = (p); access(_hp, sizeof *_hp, true, false); \
    __atomic_store_n(_hp, v, order); access(_hp, sizeof *_hp, true, true); })
#define ps3_gpu_sync_dispatch traced_dispatch
#define ps3_gpu_sync_invalidate traced_invalidate
#define ps3_gpu_push_lock traced_lock
#define ps3_gpu_push_unlock traced_unlock
#endif
#include "ppu_recomp.h"
#include "ppu_mem_reference.h"
#ifdef TRACE
#undef __atomic_load_n
#undef __atomic_store_n
#undef ps3_gpu_sync_dispatch
#undef ps3_gpu_sync_invalidate
#undef ps3_gpu_push_lock
#undef ps3_gpu_push_unlock
extern "C" {
void ps3_gpu_sync_dispatch(uint32_t, uint32_t);
void ps3_gpu_sync_invalidate(uint32_t, uint32_t);
void ps3_gpu_push_lock(void);
void ps3_gpu_push_unlock(void);
void traced_dispatch(uint32_t a, uint32_t n) { point(DISPATCH, a, n); ps3_gpu_sync_dispatch(a, n); }
void traced_invalidate(uint32_t a, uint32_t n) { point(INVALIDATE, a, n); ps3_gpu_sync_invalidate(a, n); }
void traced_lock(void) { point(TAKE, 0, 0); ps3_gpu_push_lock(); }
void traced_unlock(void) { point(GIVE, 0, 0); ps3_gpu_push_unlock(); }
}
#endif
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

static uint64_t cases;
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
        SAME(a.events == b.events);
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
    printf("PASS equivalence: %llu cases, 0 mismatches\n", (unsigned long long)cases);
}

// Two tests, because the tracker's copy is a plain memcpy that no guest load may
// overlap in a defined program (#297). COPY: the render thread owns the first half
// of a page and keeps copying GPU bytes over the lines no guest store has revoked;
// the stores must all survive. TEAR: a reader races the stores, without copies, and
// must never see a torn doubleword. In both, a neighbour registers, marks and drops
// the second half, so the shared page's flags change throughout.
static constexpr uint32_t TARGET = 0x40020000u, HALF = 2048;
static void value(uint64_t* v, uint32_t k) { v[0] = (uint64_t)k << 32 | (uint32_t)~k; v[1] = (uint64_t)(uint32_t)~k << 32 | k; }
static void put(uint32_t ea, uint32_t k, bool bytes) {
    uint64_t v[2]; value(v, k);
    if (!bytes) vm_raw_st16(ea, v);
    else for (int i = 0; i < 16; ++i) __atomic_store_n(vm_base + ea + i, ((const uint8_t*)v)[i], __ATOMIC_RELAXED);
}
// The runtime's push lock is an unfair spinlock: back-to-back holders starve the guest.
static void gap() { std::this_thread::sleep_for(std::chrono::microseconds(1)); }
static void flip_flags(std::atomic<bool>* stop) {
    while (!*stop) {
        CHECK(ps3_gpu_push_track(TARGET + HALF, HALF, 1), "neighbour registration");
        ps3_gpu_sync_mark(TARGET + HALF, HALF, PS3_GPU_SYNC_DEMAND);
        ps3_gpu_sync_mark(TARGET + HALF, HALF, 0);
        __atomic_fetch_and(&ps3_gpu_dirty_pages[TARGET >> 12], (unsigned char)~PS3_GPU_DIRTY_PAGE, __ATOMIC_RELEASE);
        ps3_gpu_push_track(TARGET + HALF, HALF, 0); gap(); }
}
static uint64_t copy_race(unsigned rounds) {
    uint64_t lost = 0;
    // GPU bytes satisfy the same hi == ~lo rule as the guest's.
    std::vector<uint32_t> gpu(HALF / 4);
    for (unsigned i = 0; i < gpu.size(); ++i) gpu[i] = i & 1 ? 0xEEEEEEEEu : 0x11111111u;
    ps3_gpu_dirty_pages[TARGET >> 12] = 0;
    for (uint32_t ea = 0; ea < HALF; ea += 16) memcpy(vm_base + TARGET + ea, gpu.data(), 16);
    std::atomic<bool> stop{false};
    std::atomic<unsigned> open{0}, stored{0};
    std::thread neighbour(flip_flags, &stop);
    std::thread guest([&] { for (unsigned r = 1; r <= rounds; ++r) {
        while (open.load(std::memory_order_acquire) != r) {}
        for (uint32_t ea = 0; ea < HALF; ea += 16) put(TARGET + ea, r * 256 + ea / 16, false);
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
            lost += v[0] != want[0] || v[1] != want[1];
        }
        ps3_gpu_push_track(TARGET, HALF, 0);
    }
    stop = true; guest.join(); neighbour.join();
    CHECK(!push_lock, "push lock left held");
    return lost;
}
static uint64_t tear_race(unsigned rounds, bool bytes, uint64_t* loads) {
    uint64_t torn = 0;
    ps3_gpu_dirty_pages[TARGET >> 12] = 0;
    for (uint32_t ea = 0; ea < HALF; ea += 16) value((uint64_t*)(vm_base + TARGET + ea), 0);
    std::atomic<bool> stop{false};
    std::thread neighbour(flip_flags, &stop);
    std::thread reader([&] { while (!stop) for (uint32_t ea = 0; ea < HALF; ea += 16) {
        uint64_t v[2]; vm_raw_ld16(v, TARGET + ea); ++*loads;
        for (uint64_t h : v) torn += (uint32_t)(h >> 32) != (uint32_t)~h; } });
    for (unsigned r = 1; r <= rounds; ++r)
        for (uint32_t ea = 0; ea < HALF; ea += 16) put(TARGET + ea, r * 256 + ea / 16, bytes);
    stop = true; reader.join(); neighbour.join();
    CHECK(!push_lock, "push lock left held");
    return torn;
}
static void concurrency() {
    const unsigned rounds = 50000;
    uint64_t loads = 0, ignored = 0;
    const uint64_t lost = copy_race(rounds), torn = tear_race(rounds, false, &loads);
    CHECK(!lost && !torn && loads, "%llu lost stores, %llu torn doublewords", (unsigned long long)lost, (unsigned long long)torn);
    printf("PASS concurrency: %u stores under copies, 0 lost; %u stores against %llu loads, 0 torn\n",
           rounds * (HALF / 16), rounds * (HALF / 16), (unsigned long long)loads);
    // The tear test must see a tear when there is one. Byte stores are atomic, so this control is defined;
    // the lost-store controls need a plain memcpy to race the tracker's, so they run in order, under TRACE.
    const uint64_t bytes = tear_race(2000, true, &ignored);
    CHECK(bytes, "byte-store control not detected");
    printf("PASS control: byte store tears %llu\n", (unsigned long long)bytes);
}

#ifdef TRACE
// The rule for C1 and C2: every flag sample, payload access and tracker call of the
// helpers as of ef8fb719, in the same order. Then the render thread can act at any
// point of an access with the same outcome.
struct Point { Kind kind; uint32_t ea; unsigned n; bool operator==(const Point&) const = default; };
static std::vector<Point> trace;
static void (*on_point)(const Point&);
static void point(Kind kind, uint32_t ea, unsigned n) {
    trace.push_back({kind, ea, n});
    if (on_point) on_point(trace.back());
}
static void access(const volatile void* p, unsigned n, bool store, bool after) {
    const uintptr_t flag = (uintptr_t)p - (uintptr_t)ps3_gpu_dirty_pages, ea = (uintptr_t)p - (uintptr_t)vm_base;
    if (flag < sizeof ps3_gpu_dirty_pages) point(after ? SAMPLED : SAMPLE, (uint32_t)flag, 0);
    else if (ea < 1ull << 32) point(store ? (after ? STORED : STORE) : (after ? LOADED : LOAD), (uint32_t)ea, n);
}

static constexpr uint32_t LINE = 0x40030000u, NEXT = LINE + 0x1000u;
static uint8_t gpu_page[8192];
enum Op { VECTOR, SCALAR, RAW };
static const char* const OPS[] = {"vector", "scalar", "raw"};
struct Access { Op op; bool store; unsigned n; uint32_t ea; };
static uint8_t guest_bytes[16];
template<class T> static T guest_value() { T v; memcpy(&v, guest_bytes, sizeof v); return v; }
static void perform(bool ref, const Access& a, uint8_t* out) {
    const ppu_mm m = ppu_mm_take();
    memcpy(out, a.store ? guest_bytes : (const uint8_t[16]){}, 16);
#define OP(name) (ref ? ref_##name : name)
#define SIZES(X) switch (a.n) { case 2: X(uint16_t, 16) break; case 4: X(uint32_t, 32) break; default: X(uint64_t, 64) }
#define SCALAR_LD(T, N) { const T v = __builtin_bswap##N(OP(vm_read##N##_mm)(&m, a.ea)); memcpy(out, &v, sizeof v); }
#define SCALAR_ST(T, N) OP(vm_write##N##_mm)(&m, a.ea, __builtin_bswap##N(guest_value<T>()));
#define RAW_LD(T, N) { const T v = ref ? ref_VM_RAW_LD(T, a.ea) : VM_RAW_LD(T, a.ea); memcpy(out, &v, sizeof v); }
#define RAW_ST(T, N) if (ref) ref_VM_RAW_ST(T, a.ea, guest_value<T>()); else VM_RAW_ST(T, a.ea, guest_value<T>());
    if (a.op == VECTOR) { if (a.store) OP(vm_raw_st16)(a.ea, guest_bytes); else OP(vm_raw_ld16)(out, a.ea); }
    else if (a.n == 1) {
        if (a.store) OP(vm_write8_mm)(&m, a.ea, guest_bytes[0]); else out[0] = OP(vm_read8_mm)(&m, a.ea);
    }
    else if (a.op == SCALAR) { if (a.store) SIZES(SCALAR_ST) else SIZES(SCALAR_LD) }
    else { if (a.store) SIZES(RAW_ST) else SIZES(RAW_LD) }
}
static void reset() {
    for (int i = 0; i < 8192; ++i) { vm_base[LINE + i] = (uint8_t)(i * 37 + 11); gpu_page[i] = (uint8_t)(0xC0 ^ (i & 63) ^ (i >> 6)); }
    for (uint32_t p : {LINE >> 12, NEXT >> 12})
        ps3_gpu_dirty_pages[p] = 0, dirty_lines[p] = deferred_lines[p] = push_lines[p] = push_reserved[p] = 0;
    push_store_epoch = 0; surface_from = 0; surface_to = 1ull << 32;
    trace.clear(); events.clear(); on_point = nullptr;
}
static void render_copy(uint32_t line) { ps3_gpu_push_copy(line, vm_base + line, gpu_page + (line - LINE), 64); }

// What the render thread does at one point. Everything but re-marking a flagged page
// takes the push lock, so a store that holds it excludes the rest.
enum Act { NOTHING, REGISTER, REGISTER_COPY, REGISTER_COPY_RETIRE, REPLACE_OWNER, COPY_OWNED, MARK, DEFER, PUBLISHED, WRITE_BACKING, ACTS };
static void render(unsigned act, uint32_t line) {
    const unsigned flags = ps3_gpu_dirty_pages[line >> 12];
    if (push_lock && !((act == MARK || act == PUBLISHED) && flags & PS3_GPU_DIRTY_PAGE) &&
        !(act == DEFER && flags & PS3_GPU_DEFERRED_PAGE) && act != WRITE_BACKING) return;
    switch (act) {
        case REPLACE_OWNER: ps3_gpu_push_track(line, 64, 0); [[fallthrough]];
        case REGISTER: ps3_gpu_push_track(line, 64, 1); break;
        case REGISTER_COPY: case REGISTER_COPY_RETIRE:
            ps3_gpu_push_track(line, 64, 1); render_copy(line);
            if (act == REGISTER_COPY_RETIRE) ps3_gpu_push_track(line, 64, 0);
            break;
        case COPY_OWNED: render_copy(line); break;
        case MARK: ps3_gpu_sync_mark(line, 64, PS3_GPU_SYNC_DEMAND); break;
        case DEFER: ps3_gpu_sync_mark(line, 64, PS3_GPU_SYNC_AT_PRESENT); break;
        case PUBLISHED: ps3_gpu_sync_mark(line, 64, PS3_GPU_SYNC_DEMAND); ps3_gpu_sync_mark(line, 64, 0); break;
        case WRITE_BACKING: for (int i = 0; i < 64; ++i) vm_base[line + i] ^= 0x55; break;   // tells which payload was read before
        default:;
    }
}
enum { CLEAN, ARMED, DEMANDED, DEFERRED, NEIGHBOUR, OWNED, OWNED_DEMANDED, STATES };
static void prepare(unsigned state, uint32_t line) {
    if (state == ARMED || state == DEMANDED || state == OWNED_DEMANDED) ps3_gpu_sync_mark(line, 64, PS3_GPU_SYNC_DEMAND);
    if (state == ARMED) ps3_gpu_sync_mark(line, 64, 0);
    if (state == DEFERRED) ps3_gpu_sync_mark(line, 64, PS3_GPU_SYNC_AT_PRESENT);
    if (state == NEIGHBOUR) ps3_gpu_push_track(line ^ 0x100, 64, 1);
    if (state == OWNED || state == OWNED_DEMANDED) ps3_gpu_push_track(line, 64, 1);
}

struct Outcome {
    uint8_t value[16]; std::vector<uint8_t> mem; std::vector<Point> trace; std::vector<uint64_t> events;
    uint64_t lines[2][4]; unsigned flags[2]; uint32_t epoch;
    bool operator==(const Outcome& o) const {
        return !memcmp(value, o.value, 16) && mem == o.mem && trace == o.trace && events == o.events &&
               !memcmp(lines, o.lines, sizeof lines) && !memcmp(flags, o.flags, sizeof flags) && epoch == o.epoch;
    }
};
static unsigned act_at, act_now; static uint32_t act_line;
static Outcome observe(bool ref, const Access& a, unsigned state, uint32_t line, unsigned surface, unsigned act, unsigned at) {
    reset(); prepare(state, line);
    if (surface == FROM_HALF) surface_from = (a.ea & ~15u) + 8; else if (surface == TO_HALF) surface_to = (a.ea & ~15u) + 8;
    act_at = at; act_now = act; act_line = line;
    on_point = [](const Point&) { if (trace.size() == act_at) render(act_now, act_line); };
    Outcome r{};
    perform(ref, a, r.value);
    on_point = nullptr;
    CHECK(!push_lock, "push lock left held");
    r.trace = trace;
    // What the renderer and the next reader make of the state the access left.
    int i = 0;
    for (uint32_t p : {LINE >> 12, NEXT >> 12}) {
        const uint64_t lines[4] = {dirty_lines[p], deferred_lines[p], push_lines[p], push_reserved[p]};
        memcpy(r.lines[i], lines, sizeof lines); r.flags[i++] = ps3_gpu_dirty_pages[p];
    }
    r.epoch = push_store_epoch; r.events = events;
    render_copy(line); ps3_gpu_sync_dispatch(line, 64);
    r.mem.assign(vm_base + LINE, vm_base + LINE + 8192);
    return r;
}
static bool same_trace() {
    std::vector<Access> all;
    for (int store = 0; store < 2; ++store) {
        for (uint32_t o : {0u, 16u, 48u, 0xFF0u}) all.push_back({VECTOR, (bool)store, 16, LINE + o});
        for (Op op : {SCALAR, RAW}) for (unsigned n : {1u, 2u, 4u, 8u})
            for (uint32_t o : {0u, 8u, 1u, 61u, 63u, 0xFF8u, 0xFF9u, 0xFFDu, 0xFFFu})   // aligned; line and page crossings
                if (n > 1 || op == SCALAR) all.push_back({op, (bool)store, n, LINE + (n == 8 || o != 8 ? o : 12u)});
    }
    uint64_t runs = 0, samples = 0;
    for (const Access& a : all) for (uint32_t line : {a.ea & ~63u, (a.ea + a.n - 1) & ~63u})
    for (unsigned state = 0; state < STATES; ++state) for (unsigned surface = WHOLE; surface <= TO_HALF; ++surface)
    for (unsigned act = 0; act < ACTS; ++act) for (unsigned at = 1;; ++at) {
        const Outcome want = observe(true, a, state, line, surface, act, at), got = observe(false, a, state, line, surface, act, at);
        ++runs;
        for (const Point& p : want.trace) samples += p.kind == SAMPLE;
        if (!(want == got)) {
            printf("FAIL trace: %s %s n=%u ea=%08x state=%u surface=%u act=%u at point %u of %zu (now %zu), traces %s\n", OPS[a.op],
                   a.store ? "store" : "load", a.n, a.ea, state, surface, act, at, want.trace.size(), got.trace.size(),
                   want.trace == got.trace ? "equal" : "differ");
            return false;
        }
        if (act == NOTHING || at >= want.trace.size()) break;
    }
    printf("PASS trace: %llu runs, same samples, payload accesses and tracker calls (%llu samples)\n", (unsigned long long)runs, (unsigned long long)samples);
    return true;
}

// The Codex counterexamples, against fixed expectations. A step runs at the first point
// where its condition holds, or after the access. A registration or copy also waits for
// the push lock, as the render thread would; a re-mark of a flagged page does not.
struct Step { bool (*when)(const Point&); void (*act)(); };
static Access now; static const Step* step; static const Step* steps_end;
static bool sampled_once(const Point& p) { return p.kind == SAMPLED; }
static bool landed(unsigned n) { return !memcmp(vm_base + now.ea, guest_bytes, n); }
static bool low_landed(const Point&) { return landed(8); }
static bool all_landed(const Point&) { return landed(now.n); }
static bool low_loaded(const Point& p) { return p.kind == LOADED && p.ea == now.ea; }
static void do_register() { CHECK(ps3_gpu_push_track(LINE, 64, 1), "registration"); }
static void do_copy() { render_copy(LINE); }
static void do_mark() { ps3_gpu_sync_mark(LINE, 64, PS3_GPU_SYNC_DEMAND); }
static bool can_run(const Step& s) {
    return !push_lock || (s.act == do_mark && ps3_gpu_dirty_pages[LINE >> 12] & PS3_GPU_DIRTY_PAGE);
}
static bool counterexample(const char* name, const Access& a, unsigned state, const std::vector<Step>& steps, bool gpu_wins) {
    bool ok = true;
    for (bool ref : {true, false}) {
        reset(); prepare(state, LINE);
        now = a; step = steps.data(); steps_end = step + steps.size();
        on_point = [](const Point& p) { while (step != steps_end && can_run(*step) && step->when(p)) (step++)->act(); };
        uint8_t out[16];
        perform(ref, a, out);
        on_point = nullptr;
        while (step != steps_end) (step++)->act();
        const bool owned = ps3_gpu_push_owned(LINE, 64);
        const uint32_t epoch = push_store_epoch;
        render_copy(LINE); ps3_gpu_sync_dispatch(LINE, 64);
        if (a.store) memcpy(out, vm_base + a.ea, 16);
        unsigned good = 0;
        for (unsigned i = 0; i < a.n; ++i)   // a load may keep the low half it read before the mark
            good += out[i] == (gpu_wins ? gpu_page[a.ea - LINE + i] : guest_bytes[i]);
        const bool pass = (good == a.n || (!a.store && a.op == VECTOR && good == 8 && !memcmp(out + 8, gpu_page + (a.ea - LINE) + 8, 8))) &&
                          (!(a.store && gpu_wins) || (owned && !epoch));
        CHECK(pass || !ref, "%s: the baseline itself fails", name);
        if (!pass) printf("FAIL %s: %u of %u bytes, owned=%d epoch=%u\n", name, good, a.n, owned, epoch);
        ok &= pass;
    }
    if (ok) printf("PASS %s\n", name);
    return ok;
}
// The lost-store controls of the concurrency test, in order instead of by thread schedule: the render
// thread registers and copies at the one point where a store without the page check loses to it.
static bool stored_whole(int how) {   // 0: checked store, 1: no page check, 2: high half before the checked low half
    reset();
    if (how == 2) memcpy(vm_base + LINE + 8, guest_bytes + 8, 8);
    CHECK(ps3_gpu_push_track(LINE, 64, 1), "registration");
    if (how == 0) vm_raw_st16(LINE, guest_bytes);
    if (how == 1) memcpy(vm_base + LINE, guest_bytes, 16);
    render_copy(LINE);
    if (how == 2) VM_RAW_ST(uint64_t, LINE, guest_value<uint64_t>());
    return !memcmp(vm_base + LINE, guest_bytes, 16);
}
static bool controls() {
    memcpy(guest_bytes, "\x12\x34\x56\x78\x9A\xBC\xDE\xF1\x21\x43\x65\x87\xA9\xCB\xED\x1F", 16);
    const bool ok = stored_whole(0) && !stored_whole(1) && !stored_whole(2);
    printf("%s controls: a checked store survives the copy; a store without the page check, or with the high half first, loses to it\n", ok ? "PASS" : "FAIL");
    return ok;
}
static bool observations() {
    memcpy(guest_bytes, "\x12\x34\x56\x78\x9A\xBC\xDE\xF1\x21\x43\x65\x87\xA9\xCB\xED\x1F", 16);
    ps3_gpu_sync_set_handler(handler);
    const Access st{VECTOR, true, 16, LINE}, ld{VECTOR, false, 16, LINE};
    bool ok = counterexample("copy before the final flag sample (#273)", st, CLEAN, {{low_landed, do_register}, {all_landed, do_copy}}, false);
    ok &= counterexample("newer registration stays owned (#295)", st, CLEAN, {{all_landed, do_register}}, true);
    ok &= counterexample("first demand mark between the halves (#294)", ld, CLEAN, {{low_loaded, do_mark}}, true);
    ok &= counterexample("re-mark between the halves (#308)", st, DEMANDED, {{low_landed, do_mark}}, false);
    for (Op op : {SCALAR, RAW, VECTOR}) for (bool store : {true, false}) {
        const Access a{op, store, op == VECTOR ? 16u : 4u, LINE};
        const std::string name = std::string(OPS[op]) + (store ? " store: registration" : " load: demand mark") + " after the first sample (#296)";
        ok &= counterexample(name.c_str(), a, CLEAN, {{sampled_once, store ? do_register : do_mark}}, !store);
    }
    return same_trace() && ok;
}
#endif

int main(int argc, char** argv) {
    vm_base = (uint8_t*)mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    CHECK(vm_base != MAP_FAILED, "mmap");
    const std::string only = argc > 1 ? argv[1] : "";
#ifdef TRACE
    { const bool ok = controls(); return !(observations() && ok); }
#else
    if (only.empty() || only == "surface") partial_surface();
    if (only.empty() || only == "equivalence") equivalence();
    if (only.empty() || only == "concurrency") concurrency();
#endif
}
