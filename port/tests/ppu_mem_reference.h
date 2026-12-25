#pragma once
/* The guest-memory helpers as of ps3recomp ef8fb719, before #52 C1/C2: verbatim
 * apart from the ref_ prefix. test_ppu_mem_helpers.cpp compares against them. */
static inline __attribute__((always_inline)) void ref_ps3_gpu_read_sync(uint32_t address, uint32_t bytes) {
    if (__builtin_expect(!bytes || (uint64_t)address + bytes > 0x100000000ull, 0)) return;
    const uint32_t first = address >> 12;
    const uint32_t last = (uint32_t)(((uint64_t)address + bytes - 1u) >> 12);
    /* Common small accesses (1-4096 B) span at most two pages; avoid the loop
     * and acquire barriers on the zero-dirty fast path. ps3_gpu_sync_dispatch
     * acquires dirty_lines[p] and sync_handler when a page flag is set. */
    if (__builtin_expect(bytes <= 4096u, 1)) {
        if (__builtin_expect((__atomic_load_n(&ps3_gpu_dirty_pages[first], __ATOMIC_RELAXED) |
                              __atomic_load_n(&ps3_gpu_dirty_pages[last], __ATOMIC_RELAXED)) & PS3_GPU_DIRTY_PAGE, 0)) {
            ps3_gpu_sync_dispatch(address, bytes);
        }
        return;
    }
    for (uint32_t p = first; p <= last; ++p)
        if (__builtin_expect(__atomic_load_n(&ps3_gpu_dirty_pages[p], __ATOMIC_RELAXED) & PS3_GPU_DIRTY_PAGE, 0)) {
            ps3_gpu_sync_dispatch(address, bytes); return;
        }
}
static inline __attribute__((always_inline)) unsigned ref_ps3_gpu_write_flags(uint32_t first, uint32_t last) {
    unsigned flags = __atomic_load_n(&ps3_gpu_dirty_pages[first >> 12], __ATOMIC_RELAXED) |
                     __atomic_load_n(&ps3_gpu_dirty_pages[last >> 12], __ATOMIC_RELAXED);
    for (uint32_t p = (first >> 12) + 1; p < (last >> 12); ++p)
        flags |= __atomic_load_n(&ps3_gpu_dirty_pages[p], __ATOMIC_RELAXED);
    return flags;
}
#define ref_VM_RAW_LD(T, ea) ({ ref_ps3_gpu_read_sync((uint32_t)(ea), sizeof(T)); const uint8_t* _p = vm_base + (uint32_t)(ea); T _v; \
    if (!((uintptr_t)_p & (sizeof(T) - 1))) _v = __atomic_load_n((const T*)_p, __ATOMIC_RELAXED); \
    else memcpy(&_v, _p, sizeof(T)); _v; })
static inline __attribute__((always_inline)) int ref_vm_raw_store_begin(uint32_t ea, uint32_t n)
{
    if (!n) return 0;
    const uint32_t last = ea <= 0xFFFFFFFFu - (n - 1u) ? ea + n - 1u : 0xFFFFFFFFu;
    const unsigned flags = ref_ps3_gpu_write_flags(ea, last);
    const int locked = (flags & PS3_GPU_PUSH_PAGE) != 0;
    if (__builtin_expect(locked, 0)) ps3_gpu_push_lock();
    if (__builtin_expect(flags, 0)) ps3_gpu_sync_invalidate(ea, n);
    return locked;
}
static inline __attribute__((always_inline)) void ref_vm_raw_store_end(int locked)
{
    if (__builtin_expect(locked, 0)) ps3_gpu_push_unlock();
}
#define ref_VM_RAW_ST(T, ea, val) do { const uint32_t _ea = (uint32_t)(ea); \
    uint8_t* _p = vm_base + _ea; T _v = (val); int _locked = ref_vm_raw_store_begin(_ea, sizeof(T)); \
    if (!((uintptr_t)_p & (sizeof(T) - 1))) __atomic_store_n((T*)_p, _v, __ATOMIC_RELAXED); \
    else memcpy(_p, &_v, sizeof(T)); \
    ref_vm_raw_store_end(_locked); } while (0)
static inline __attribute__((always_inline)) void ref_vm_raw_ld16(void* dst, uint64_t ea) {   /* quadword-aligned */
    uint64_t lo = ref_VM_RAW_LD(uint64_t, ea), hi = ref_VM_RAW_LD(uint64_t, ea + 8);
    memcpy(dst, &lo, 8); memcpy((uint8_t*)dst + 8, &hi, 8); }
static inline __attribute__((always_inline)) void ref_vm_raw_st16(uint64_t ea, const void* src) {
    uint64_t lo, hi; memcpy(&lo, src, 8); memcpy(&hi, (const uint8_t*)src + 8, 8);
    ref_VM_RAW_ST(uint64_t, ea, lo); ref_VM_RAW_ST(uint64_t, ea + 8, hi); }
/* Only called after the range check, so ea + n - 1 cannot wrap. */
static inline __attribute__((always_inline)) unsigned ref_vm_mm_gpu_flags(uint32_t ea, uint32_t n)
{
    return (__atomic_load_n(&ps3_gpu_dirty_pages[ea >> 12], __ATOMIC_RELAXED) |
            __atomic_load_n(&ps3_gpu_dirty_pages[(ea + n - 1u) >> 12], __ATOMIC_RELAXED));
}
static inline __attribute__((always_inline)) int ref_vm_mm_ok(const ppu_mm* m, uint32_t ea, uint32_t n)
{
    return vm_mm_in(m->ld_span, ea, n) &&
           !__builtin_expect(ref_vm_mm_gpu_flags(ea, n) & PS3_GPU_DIRTY_PAGE, 0);
}
static inline __attribute__((always_inline)) int ref_vm_mm_st_ok(const ppu_mm* m, uint32_t ea, uint32_t n)
{
    if (!__builtin_expect(vm_mm_in(m->st_span, ea, n), 1) ||
        __builtin_expect((g_barrier_sync_watch | g_null_sweep_hi) != 0, 0))
        return 0;
    if (__builtin_expect(ref_vm_mm_gpu_flags(ea, n), 0)) return 0;
    /* Relaxed atomic reads, as spu_coh_line_reserved: the SPU side publishes
     * the pointer and fetch_or's bits concurrently. */
    const unsigned char* bits = __atomic_load_n(&g_spu_coh_bits, __ATOMIC_RELAXED);
    if (bits) { const uint32_t line = ea >> 7;
        if ((__atomic_load_n(&bits[line >> 3], __ATOMIC_RELAXED) >> (line & 7)) & 1u) return 0; }
    return 1;
}
static inline __attribute__((always_inline)) uint8_t ref_vm_read8_mm(const ppu_mm* m, uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ref_vm_mm_ok(m, ea, 1), 1)) return __atomic_load_n(m->vb + ea, __ATOMIC_RELAXED);
    return vm_read8(a);
}
static inline __attribute__((always_inline)) uint16_t ref_vm_read16_mm(const ppu_mm* m, uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ref_vm_mm_ok(m, ea, 2), 1)) {   /* aligned: single-copy atomic, as on Cell */
        uint16_t v;
        if (!(ea & 1u)) v = __atomic_load_n((const uint16_t*)(m->vb + ea), __ATOMIC_RELAXED);
        else memcpy(&v, m->vb + ea, 2);
        return __builtin_bswap16(v); }
    return vm_read16(a);
}
static inline __attribute__((always_inline)) uint32_t ref_vm_read32_mm(const ppu_mm* m, uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ref_vm_mm_ok(m, ea, 4), 1) && __builtin_expect(ea != m->poll, 1)) {   /* aligned: single-copy atomic, as on Cell */
        uint32_t v;
        if (!(ea & 3u)) v = __atomic_load_n((const uint32_t*)(m->vb + ea), __ATOMIC_RELAXED);
        else memcpy(&v, m->vb + ea, 4);
        return __builtin_bswap32(v); }
    return vm_read32(a);
}
static inline __attribute__((always_inline)) uint64_t ref_vm_read64_mm(const ppu_mm* m, uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ref_vm_mm_ok(m, ea, 8), 1)) {   /* aligned: single-copy atomic, as on Cell */
        uint64_t v;
        if (!(ea & 7u)) v = __atomic_load_n((const uint64_t*)(m->vb + ea), __ATOMIC_RELAXED);
        else memcpy(&v, m->vb + ea, 8);
        return __builtin_bswap64(v); }
    return vm_read64(a);
}
static inline __attribute__((always_inline)) void ref_vm_write8_mm(const ppu_mm* m, uint64_t a, uint8_t v)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ref_vm_mm_st_ok(m, ea, 1), 1)) { __atomic_store_n(m->vb + ea, v, __ATOMIC_RELAXED); return; }
    vm_write8(a, v);
}
static inline __attribute__((always_inline)) void ref_vm_write16_mm(const ppu_mm* m, uint64_t a, uint16_t v)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ref_vm_mm_st_ok(m, ea, 2), 1)) {   /* aligned: single-copy atomic, as on Cell */
        const uint16_t be = __builtin_bswap16(v);
        if (!(ea & 1u)) __atomic_store_n((uint16_t*)(m->vb + ea), be, __ATOMIC_RELAXED);
        else memcpy(m->vb + ea, &be, 2);
        return; }
    vm_write16(a, v);
}
static inline __attribute__((always_inline)) void ref_vm_write32_mm(const ppu_mm* m, uint64_t a, uint32_t v)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ref_vm_mm_st_ok(m, ea, 4), 1) && __builtin_expect(ea != m->put, 1)) {
        const uint32_t be = __builtin_bswap32(v);
        if (!(ea & 3u)) __atomic_store_n((uint32_t*)(m->vb + ea), be, __ATOMIC_RELAXED);
        else memcpy(m->vb + ea, &be, 4);
        return; }
    vm_write32(a, v);
}
static inline __attribute__((always_inline)) void ref_vm_write64_mm(const ppu_mm* m, uint64_t a, uint64_t v)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ref_vm_mm_st_ok(m, ea, 8), 1)) {
        const uint64_t be = __builtin_bswap64(v);
        if (!(ea & 7u)) __atomic_store_n((uint64_t*)(m->vb + ea), be, __ATOMIC_RELAXED);
        else memcpy(m->vb + ea, &be, 8);
        return; }
    vm_write64(a, v);
}
