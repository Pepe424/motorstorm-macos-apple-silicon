#include "ppu_store_inline.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>

uint8_t* vm_base;
int vm_inline_ok = 1;
extern "C" int vm_store_inline_ok = 1;
uint32_t ppu_vm_size;
uint32_t ppu_hle_inject_base = 0x20000000u;
extern "C" int vm_inline_st_ok = 1;
extern "C" uint32_t g_barrier_sync_watch = 0, g_null_sweep_hi = 0;
extern "C" const unsigned char* g_spu_coh_bits = nullptr;
extern "C" unsigned char g_spu_coh_bitmap[1u << 22];
unsigned char g_spu_coh_bitmap[1u << 22];
extern "C" unsigned char ps3_gpu_dirty_pages[1u << 20];
unsigned char ps3_gpu_dirty_pages[1u << 20];

static unsigned slow_calls;
static unsigned inv_calls;
static uint32_t last_inv_ea, last_inv_bytes;
static unsigned lock_calls;
static bool locked, inv_locked;
static uint8_t payload[16];   // what the store under test must have written before it unlocks

extern "C" void ps3_gpu_push_lock(void) { assert(!locked); locked = true; ++lock_calls; }
extern "C" void ps3_gpu_push_unlock(void) {
    assert(locked && inv_locked);
    assert(!memcmp(vm_base + last_inv_ea, payload + (last_inv_ea & 15), last_inv_bytes));
    locked = false;
}

extern "C" void ps3_gpu_sync_invalidate(uint32_t ea, uint32_t bytes)
{
    ++inv_calls;
    last_inv_ea = ea;
    last_inv_bytes = bytes;
    inv_locked = locked;
}

static void slow_store(uint64_t a, uint64_t v, unsigned n)
{
    ++slow_calls;
    for (unsigned i = 0; i < n; ++i)
        vm_base[(uint32_t)a + i] = (uint8_t)(v >> (8 * (n - 1 - i)));
}

#undef vm_write8
#undef vm_write16
#undef vm_write32
#undef vm_write64
extern "C" {
void vm_write8(uint64_t a, uint8_t v) { slow_store(a, v, 1); }
void vm_write16(uint64_t a, uint16_t v) { slow_store(a, v, 2); }
void vm_write32(uint64_t a, uint32_t v) { slow_store(a, v, 4); }
void vm_write64(uint64_t a, uint64_t v) { slow_store(a, v, 8); }
}
#define vm_write8(a, v)  ms_vm_write8_inl((a), (v))
#define vm_write16(a, v) ms_vm_write16_inl((a), (v))
#define vm_write32(a, v) ms_vm_write32_inl((a), (v))
#define vm_write64(a, v) ms_vm_write64_inl((a), (v))

static void store(unsigned n, uint64_t a, uint64_t v)
{
    switch (n) {
    case 1: vm_write8(a, (uint8_t)v); break;
    case 2: vm_write16(a, (uint16_t)v); break;
    case 4: vm_write32(a, (uint32_t)v); break;
    default: vm_write64(a, v); break;
    }
}

static void reserve(uint32_t ea) { g_spu_coh_bitmap[(ea >> 7) >> 3] |= (unsigned char)(1u << ((ea >> 7) & 7)); }

static void check(unsigned n, uint64_t a, bool expect_slow)
{
    const uint32_t ea = (uint32_t)a;
    const uint64_t v = 0x8877665544332211ull ^ ((uint64_t)ea * 0x9E3779B97F4A7C15ull);
    memset(vm_base + ea - 8, 0xA5, n + 16);
    const unsigned before = slow_calls;
    store(n, a, v);
    if ((slow_calls != before) != expect_slow) {
        fprintf(stderr, "store%u 0x%08x: slow=%d expected %d\n", n * 8, ea, slow_calls != before, expect_slow);
        abort();
    }
    for (unsigned i = 0; i < 8; ++i) assert(vm_base[ea - 8 + i] == 0xA5);
    for (unsigned i = 0; i < n; ++i) assert(vm_base[ea + i] == (uint8_t)(v >> (8 * (n - 1 - i))));
    for (unsigned i = 0; i < 8; ++i) assert(vm_base[ea + n + i] == 0xA5);
}

/* `off` is true when a diagnostic disables every fast store. */
static void check_all(bool off, uint32_t vm_size)
{
    static const unsigned widths[] = {1, 2, 4, 8};
#if defined(__APPLE__)
    (void)vm_size;
    /* Apple hosts always back [0, 0xE0000000) (constant span in ppu_store_inline.h). */
    const uint32_t end = 0xE0000000u;
#else
    const uint32_t end = vm_size && vm_size < 0xE0000000u ? vm_size : 0xE0000000u;
#endif
    for (unsigned n : widths) {
        for (uint32_t o = 0; o < 8; ++o) {
            check(n, 0x10000u + o, off);
            check(n, 0x40000000u + o, off);
            check(n, (0x1234567ull << 32) | (0x40001000u + o), off);
            check(n, 0xFFF0u + o, true);
            check(n, 0xE0000000u + o, true);
            check(n, 0xE0040010u + o, true);
            check(n, 0xFFFFFFC0u + o, true);
        }
        // Last bytes below the end of the mapping (or the raw-SPU window).
        check(n, end - n, off);
        check(n, end - n + 1, true);
        check(n, end, true);

        // Reserved lines, on the first or the last line a store touches.
        memset(g_spu_coh_bitmap, 0, sizeof g_spu_coh_bitmap);
        reserve(0x40002000u);
        reserve(0x40003080u);
        check(n, 0x40002000u, true);
        check(n, 0x4000207Fu - (n - 1), true);
        check(n, 0x40002080u, off);
        check(n, 0x40001FF8u, off);
        if (n > 1) {
            check(n, 0x40001FFFu, true);              // last line reserved
            check(n, 0x4000307Fu, true);              // crosses into reserved line
            check(n, 0x400030FFu, true);              // first reserved, last clear
            check(n, 0x40002FFFu, off);               // both touched lines clear
        }
        check(n, 0x40003100u, off);
        memset(g_spu_coh_bitmap, 0, sizeof g_spu_coh_bitmap);

        // GPU-dirty pages must route through slow path and raw stores must invalidate.
        ps3_gpu_dirty_pages[0x40002000u >> 12] = 1;
        check(n, 0x40002000u, true);
        if (n > 1) check(n, 0x40001FFFu, true);
        check(n, 0x40003000u, off);
        ps3_gpu_dirty_pages[0x40002000u >> 12] = 0;
    }

    // The gcm put word is special to 32-bit stores only.
    for (unsigned n : widths) check(n, 0x20002000u, off || n == 4);
    check(4, 0x20002004u, off);

    // vm_raw_st16 invalidation check
    {
        uint8_t vec[16];
        for (uint8_t i = 0; i < 16; ++i) vec[i] = (uint8_t)(0x30u + i);
        memcpy(payload, vec, 16);
        inv_calls = lock_calls = 0;
        vm_raw_st16(0x40004000u, vec);
        assert(inv_calls == 0 && lock_calls == 0);
        assert(memcmp(vm_base + 0x40004000u, vec, 16) == 0);

        ps3_gpu_dirty_pages[0x40004000u >> 12] = 1;
        vm_raw_st16(0x40004010u, vec);
        assert(inv_calls == 2 && last_inv_ea == 0x40004018u && last_inv_bytes == 8u && !locked);
        assert(memcmp(vm_base + 0x40004010u, vec, 16) == 0);
        ps3_gpu_dirty_pages[0x40004000u >> 12] = 0;

        // A push page: revoke and store each half under the copy lock, for both raw forms.
        ps3_gpu_dirty_pages[0x40004000u >> 12] = PS3_GPU_PUSH_PAGE;
        lock_calls = 0;
        inv_locked = false;
        vm_raw_st16(0x40004020u, vec);
        assert(inv_calls == 4 && last_inv_ea == 0x40004028u && last_inv_bytes == 8u && inv_locked && lock_calls == 2 && !locked);
        const uint32_t word = 0x11223344u;
        memcpy(payload, &word, 4);
        inv_locked = false;
        VM_RAW_ST(uint32_t, 0x40004030u, word);
        assert(inv_calls == 5 && last_inv_ea == 0x40004030u && last_inv_bytes == 4u && inv_locked && lock_calls == 3 && !locked);
        ps3_gpu_dirty_pages[0x40004000u >> 12] = 0;
    }
}

int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "plain";
    bool off = false;
    uint32_t vm_size = 0;
    if (!strcmp(mode, "size")) vm_size = 0x50000000u;
    else if (!strcmp(mode, "tiny")) { vm_size = 0x10000u; off = true; }
    else if (strcmp(mode, "plain")) { setenv(mode, "1", 1); off = true; }
    vm_store_inline_ok = (off && strcmp(mode, "tiny")) ? 0 : 1;
    void* mem = mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    assert(mem != MAP_FAILED);
    vm_base = (uint8_t*)mem;
    ppu_vm_size = vm_size;
    if (!strcmp(mode, "tiny")) {
        check(4, 0x8000u, true);
#if !defined(__APPLE__)
        check(4, 0x40000000u, true);
#endif
    } else {
        check_all(off, vm_size);
    }
    // Configuration is read once, on the first store of the unit.
    if (off && strcmp(mode, "tiny")) {
        unsetenv(mode);
        check(4, 0x40000000u, true);
    }
    printf("PPU inline stores (%s): PASS\n", mode);
    return 0;
}
