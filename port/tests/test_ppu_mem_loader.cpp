// The lifter's scalar and raw guest-memory helpers over the real ppu_loader.cpp
// and guest_read_sync.c (#52 C2): what an access that leaves the inline path does.
// Each access runs with the helpers as of ef8fb719 and with the current ones, and
// against the expected range, register, FIFO and SPU reservation side effects.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
#include "ppu_recomp.h"
#include "ppu_mem_reference.h"
#include "win32_compat.h"

#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

static constexpr uint32_t INJECT = 0x20000000u, PUT = INJECT + 0x2000u, POLL = INJECT + 0x2008u;
static constexpr uint32_t SIZE = 0x50000000u, RAW_REG = 0xE0040000u + 0x4024u;
static constexpr uint32_t REG_VALUE = 0xCAFEF00Du;
enum { LOCK = 1, NOTIFY, RELEASE, COMMIT, PUT_HOOK, POLL_HOOK, REG_LOAD, REG_STORE, SYNC };
static std::vector<uint64_t> events;
extern const func_entry function_table[] = {{}};
extern const uint64_t function_table_count = 0;
static void event(unsigned kind, uint32_t ea, unsigned n = 0) { events.push_back((uint64_t)kind << 40 | (uint64_t)n << 32 | ea); }
static bool line_locked;
static uint8_t expected[8];   // the bytes the current store must leave at expected_at
static uint32_t expected_at;
static unsigned expected_n;
static void check_landed(const char* where) {
    CHECK(!memcmp(vm_base + expected_at, expected, expected_n), "%s before the store landed at %08x", where, expected_at);
}

extern "C" {
uint8_t* vm_base;
uint32_t ps3_hle_count(void) { return 0; }
uint32_t ppu_hle_inject_base = INJECT;
extern uint32_t ppu_vm_size;
extern const unsigned char* g_spu_coh_bits;
extern void (*g_spu_coh_commit_fn)(uint32_t);
void cellGcm_put_on_store(void) { check_landed("put hook"); event(PUT_HOOK, PUT); }
void cellGcm_ref_on_poll(void) { event(POLL_HOOK, POLL); }
int spu_coh_is_reserved(uint32_t) { return 0; }
uint64_t spu_lockline_lock_range(uint32_t ea, size_t n) { CHECK(!line_locked, "nested"); line_locked = true; event(LOCK, ea, (unsigned)n); return 0x55; }
void spu_coh_notify_write(uint32_t ea) { CHECK(line_locked, "unlocked"); check_landed("notify"); event(NOTIFY, ea & ~127u); }
void spu_lockline_release_mask(uint64_t mask) { CHECK(line_locked && mask == 0x55, "mask"); line_locked = false; event(RELEASE, 0); }
void spu_lockline_lock(void) { abort(); }
void spu_lockline_unlock(void) { abort(); }
int spu_raw_reg_load(uint32_t ea, uint32_t* out) { event(REG_LOAD, ea); *out = REG_VALUE; return 1; }
void spu_raw_reg_store(uint32_t ea, uint32_t v, unsigned width) { event(REG_STORE, ea, width); CHECK(v == 0x01020304u, "%08x", v); }
DWORD GetFileAttributesA(const char*) { return INVALID_FILE_ATTRIBUTES; }
}
static void committed(uint32_t ea) { CHECK(!line_locked, "commit under the line lock"); event(COMMIT, ea & ~127u); }
static void sync_handler(uint32_t a, uint32_t n) {
    event(SYNC, a, n);
    for (uint64_t i = a & ~63u; i < (((uint64_t)a + n + 63) & ~63ull); ++i) vm_base[i] = (uint8_t)(0xC0 ^ i ^ (i >> 6));
    ps3_gpu_sync_mark(a & ~63u, (uint32_t)((((uint64_t)a + n + 63) & ~63ull) - (a & ~63u)), 0);
}

static unsigned char spu_bits[1u << 22];
static bool reserved(uint32_t ea) { return spu_bits[ea >> 10] >> (ea >> 7 & 7) & 1; }
enum { CLEAN, DEMAND, DEFERRED, PUSH, STATES };
struct Result { uint8_t mem[256]; uint64_t value; unsigned dirty, owned; uint32_t epoch; std::vector<uint64_t> events; };

static Result run(bool ref, bool store, unsigned n, uint32_t ea, unsigned state) {
    const uint32_t from = (uint32_t)std::min<uint64_t>(ea < 128 ? 0 : (ea & ~63u) - 64, 0x100000000ull - 256);
    for (unsigned i = 0; i < 256; ++i) vm_base[from + i] = (uint8_t)(i * 37 + 11);
    if (state == PUSH) CHECK(ps3_gpu_push_track(from, 256, 1), "track");
    else if (state) ps3_gpu_sync_mark(from, 256, state == DEMAND ? PS3_GPU_SYNC_DEMAND : PS3_GPU_SYNC_AT_PRESENT);
    const uint32_t epoch = ps3_gpu_push_store_epoch();
    const uint64_t a = 0x1234500000000ull | ea, v = 0x0102030401020304ull;
    static const uint8_t big_endian[8] = {1, 2, 3, 4, 1, 2, 3, 4};
    memcpy(expected, big_endian + (n < 4 ? 4 - n : 0), n);
    expected_at = ea; expected_n = n;
    events.clear();
    const ppu_mm m = ppu_mm_take();
    Result r{};
#define OP(name) (ref ? ref_##name : name)
    if (store) switch (n) {
        case 1: OP(vm_write8_mm)(&m, a, (uint8_t)v); break;
        case 2: OP(vm_write16_mm)(&m, a, (uint16_t)v); break;
        case 4: OP(vm_write32_mm)(&m, a, (uint32_t)v); break;
        default: OP(vm_write64_mm)(&m, a, v);
    } else switch (n) {
        case 1: r.value = OP(vm_read8_mm)(&m, a); break;
        case 2: r.value = OP(vm_read16_mm)(&m, a); break;
        case 4: r.value = OP(vm_read32_mm)(&m, a); break;
        default: r.value = OP(vm_read64_mm)(&m, a);
    }
#undef OP
    r.events = events;
    CHECK(!line_locked, "line lock left held");
    ps3_gpu_push_lock(); ps3_gpu_push_unlock();   // a leaked lock spins here until the deadline
    memcpy(r.mem, vm_base + from, 256);
    for (unsigned i = 0; i < 4; ++i) {
        r.dirty |= (unsigned)ps3_gpu_sync_line_dirty(from + i * 64) << i;
        r.owned |= (unsigned)ps3_gpu_push_owned(from + i * 64, 64) << i;
    }
    r.epoch = ps3_gpu_push_store_epoch() - epoch;
    if (state == PUSH) ps3_gpu_push_track(from, 256, 0);
    ps3_gpu_sync_mark(from, 256, 0);
    ps3_gpu_dirty_pages[from >> 12] = ps3_gpu_dirty_pages[(from + 255) >> 12] = 0;

    // Absolute expectations, for the current helpers only.
    if (ref) return r;
#define SAME(c) CHECK(c, "store=%d n=%u ea=%08x state=%u", store, n, ea, state)
    const uint32_t last = ea + n - 1;
    const bool outside = ppu_vm_size && (uint64_t)ea + n > ppu_vm_size, null_store = store && ea < 0x1000;
    std::vector<uint64_t> want;
    auto add = [&](unsigned kind, uint32_t at, unsigned bytes = 0) { want.push_back((uint64_t)kind << 40 | (uint64_t)bytes << 32 | at); };
    if (!outside && !null_store) {
        const bool two = (ea ^ last) & ~127u;
        if (store && (reserved(ea) || reserved(last))) {
            add(LOCK, ea, n); add(NOTIFY, ea & ~127u); if (two) add(NOTIFY, last & ~127u);
            add(RELEASE, 0); add(COMMIT, ea & ~127u); if (two) add(COMMIT, last & ~127u);
        }
        if (!store && state == DEMAND) add(SYNC, ea, n);
        if (n == 4 && ea == PUT && store) add(PUT_HOOK, PUT);
        if (n == 4 && ea == POLL && !store) add(POLL_HOOK, POLL);
        if (n == 4 && ea == RAW_REG) { if (store) add(REG_STORE, ea, 4); else add(REG_LOAD, ea); }
        // An unaligned store that nothing sends to the loader checks only its first SPU
        // line, so a reservation of the second goes unnoticed, as before C2 (#52).
        const bool missed = store && ea & (n - 1) && !reserved(ea) && reserved(last) && r.events.empty();
        SAME(r.events == want || (missed && (state == CLEAN || state == DEFERRED)));
        if (store) {
            SAME(!memcmp(r.mem + (ea - from), expected, n));
            const unsigned touched = 1u << ((ea - from) / 64) | 1u << ((last - from) / 64);
            if (state == PUSH) SAME(r.owned == (15u & ~touched) && r.epoch == 1);
            if (state == DEMAND) SAME(r.dirty == (15u & ~touched));
        }
        if (n == 4 && ea == RAW_REG && !store) SAME(r.value == REG_VALUE);
    } else {
        SAME(r.events.empty());
        if (!store) SAME(!r.value);
        else for (unsigned i = 0; i < 256; ++i) SAME(r.mem[i] == (uint8_t)(i * 37 + 11));
    }
    return r;
}

int test_ppu_icall(bool diagnostics);

int main(int argc, char** argv) {
    if (argc == 2) {
        CHECK(strcmp(argv[1], "icall") == 0 || strcmp(argv[1], "icall-diag") == 0,
              "unknown test mode: %s", argv[1]);
        return test_ppu_icall(strcmp(argv[1], "icall-diag") == 0);
    }
    signal(SIGALRM, [](int) {
        static const char why[] = "FAIL deadline: the loader suite is stuck, most likely on a push lock that an access left held\n";
        (void)!write(2, why, sizeof why - 1); _exit(1);
    });
    alarm(120);
    vm_base = (uint8_t*)mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    CHECK(vm_base != MAP_FAILED, "mmap");
    ps3_gpu_sync_set_handler(sync_handler);
    g_spu_coh_bits = spu_bits;
    g_spu_coh_commit_fn = committed;
    std::vector<uint32_t> eas = {0x0FFFu - 8, 0x8u, RAW_REG};
    for (uint32_t edge : {0x40004000u, 0x40004040u, 0x40004080u, PUT, POLL, SIZE, 0x60000000u})
        for (uint32_t o = 0; o < 24; ++o) eas.push_back(edge - 12 + o);
    unsigned cases = 0, dropped = 0;
    for (uint32_t size : {0u, SIZE}) {
        ppu_vm_size = size;
        for (uint32_t ea : eas) for (unsigned state = 0; state < STATES; ++state) for (unsigned spu = 0; spu < 4; ++spu)
        for (unsigned n : {1u, 2u, 4u, 8u}) for (int store = 0; store < 2; ++store) {
            const uint32_t line = ea >> 7;
            if (spu & 1) spu_bits[line >> 3] |= (unsigned char)(1u << (line & 7));
            if (spu & 2) spu_bits[(line + 1) >> 3] |= (unsigned char)(1u << ((line + 1) & 7));
            const Result a = run(true, store, n, ea, state), b = run(false, store, n, ea, state);
            SAME(!memcmp(a.mem, b.mem, 256) && a.value == b.value && a.dirty == b.dirty && a.owned == b.owned && a.epoch == b.epoch);
            SAME(a.events == b.events);
            dropped += size && (uint64_t)ea + n > size;
            ++cases;
            spu_bits[line >> 3] = spu_bits[(line + 1) >> 3] = 0;
        }
    }
    CHECK(dropped, "expected cases never exercised");
    printf("PASS real loader: %u cases, 0 mismatches (%u out of range)\n", cases, dropped);
}
