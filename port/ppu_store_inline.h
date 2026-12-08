#pragma once
#include "ppu_const_globals.h"
/* Inline fast path for lifted guest stores. A plain store to ordinary guest
 * memory skips the out-of-line call; every store the runtime's vm_write*
 * treats specially still calls it unchanged: store watches, the null page and
 * null sweeps, the end of the mapping, raw-SPU problem state (0xE0000000 and
 * above) and lines an SPU has reserved, which need the coherent store and
 * reservation loss. */
#include "ppu_recomp.h"
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif
/* One bit per 128-byte line, never cleared (spu_coherency.c). */
extern unsigned char g_spu_coh_bitmap[];
#ifdef __cplusplus
}
#endif

/* Read on the first store of this unit: guest stores eligible for the fast
 * path are those with 0x10000 <= ea and ea + n <= 0x10000 + ms_store_span.
 * Zero disables the fast path. The diagnostics that make vm_write* act on an
 * ordinary store are armed only by these variables (PPU_WWATCH/PPU_WVAL:
 * barrier_watch_hit; SPU_ATOM_EA: g_barrier_sync_watch; PS3_NULL_SWEEP:
 * g_null_sweep_hi), and ppu_vm_size is fixed before guest code runs. */
static uint64_t ms_store_span;
static int ms_store_ready;

static __attribute__((noinline, cold)) uint64_t ms_store_configure(void)
{
    if (!__atomic_load_n(&ms_store_ready, __ATOMIC_ACQUIRE)) {
        const int diagnostics = getenv("PPU_WWATCH") || getenv("PPU_WVAL") ||
                                getenv("SPU_ATOM_EA") || getenv("PS3_NULL_SWEEP");
        const uint32_t end = ppu_vm_size && ppu_vm_size < 0xE0000000u ? ppu_vm_size : 0xE0000000u;
        const uint64_t span = diagnostics || end <= 0x10000u ? 0 : (uint64_t)end - 0x10000u;
        __atomic_store_n(&ms_store_span, span, __ATOMIC_RELAXED);
        __atomic_store_n(&ms_store_ready, 1, __ATOMIC_RELEASE);
    }
    return __atomic_load_n(&ms_store_span, __ATOMIC_RELAXED);
}

/* Relaxed: a clear bit is a value spu_coh_is_reserved's acquire load could
 * also return, a set bit sends the store to vm_write*, which checks again,
 * and the guest store depends on this load through the branch. */
static inline __attribute__((always_inline)) int ms_store_line_reserved(uint32_t ea)
{
    const uint32_t line = ea >> 7;
    return (__atomic_load_n(&g_spu_coh_bitmap[line >> 3], __ATOMIC_RELAXED) >> (line & 7)) & 1u;
}

static inline __attribute__((always_inline)) int ms_store_fast(uint32_t ea, uint32_t n)
{
    const uint64_t offset = (uint64_t)(uint32_t)(ea - 0x10000u) + n;
#if defined(__APPLE__)
    /* Apple hosts back exactly [0, 0xE0000000): a constant span. */
    if (__builtin_expect(!ms_store_inline_ok_c || offset > 0xE0000000u - 0x10000u, 0)) return 0;
    if (__builtin_expect(ps3_gpu_dirty_pages[ea >> 12] | ps3_gpu_dirty_pages[(ea + n - 1u) >> 12], 0)) return 0;
    if (ms_store_line_reserved(ea)) return 0;
    if ((ea & 127u) > 128u - n && ms_store_line_reserved(ea + n - 1u)) return 0;
    return 1;
#endif
    if (__builtin_expect(offset > __atomic_load_n(&ms_store_span, __ATOMIC_RELAXED), 0) &&
        (__atomic_load_n(&ms_store_ready, __ATOMIC_RELAXED) || offset > ms_store_configure()))
        return 0;
    if (__builtin_expect(ps3_gpu_dirty_pages[ea >> 12] | ps3_gpu_dirty_pages[(ea + n - 1u) >> 12], 0)) return 0;
    /* A bit set before the coherence layer is armed only costs the slow path. */
    if (ms_store_line_reserved(ea)) return 0;
    if ((ea & 127u) > 128u - n && ms_store_line_reserved(ea + n - 1u)) return 0;
    return 1;
}

/* One host store per guest store: arm64 str is single-copy atomic when the
 * address is aligned, as VM_RAW_ST's aligned atomic store is. */
typedef uint16_t __attribute__((aligned(1), may_alias)) ms_store_u16;
typedef uint32_t __attribute__((aligned(1), may_alias)) ms_store_u32;
typedef uint64_t __attribute__((aligned(1), may_alias)) ms_store_u64;

static inline __attribute__((always_inline)) void vm_write8_inl(uint64_t a, uint8_t v)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ms_store_fast(ea, 1), 1)) { *(volatile uint8_t*)(MS_VM_BASE + ea) = v; return; }
    vm_write8(a, v);
}
static inline __attribute__((always_inline)) void vm_write16_inl(uint64_t a, uint16_t v)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ms_store_fast(ea, 2), 1)) {
        *(volatile ms_store_u16*)(MS_VM_BASE + ea) = __builtin_bswap16(v);
        return;
    }
    vm_write16(a, v);
}
static inline __attribute__((always_inline)) void vm_write32_inl(uint64_t a, uint32_t v)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ms_store_fast(ea, 4), 1)) {
        *(volatile ms_store_u32*)(MS_VM_BASE + ea) = __builtin_bswap32(v);
        return;
    }
    vm_write32(a, v);
}
static inline __attribute__((always_inline)) void vm_write64_inl(uint64_t a, uint64_t v)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ms_store_fast(ea, 8), 1)) {
        *(volatile ms_store_u64*)(MS_VM_BASE + ea) = __builtin_bswap64(v);
        return;
    }
    vm_write64(a, v);
}

#define vm_write8(a, v)  vm_write8_inl((a), (v))
#define vm_write16(a, v) vm_write16_inl((a), (v))
#define vm_write32(a, v) vm_write32_inl((a), (v))
#define vm_write64(a, v) vm_write64_inl((a), (v))

static inline __attribute__((always_inline)) void vm_raw_st16_inl(uint64_t a, const void* src)
{
    const uint32_t ea = (uint32_t)a;
    const uint32_t last = (ea <= 0xFFFFFFFFu - 15u) ? (ea + 15u) : 0xFFFFFFFFu;
    if (__builtin_expect(ps3_gpu_dirty_pages[ea >> 12] | ps3_gpu_dirty_pages[last >> 12], 0))
        ps3_gpu_sync_invalidate(ea, 16u);
    vm_raw_st16(a, src);
}
#define vm_raw_st16(a, src) vm_raw_st16_inl((a), (src))

#undef VM_RAW_ST
#define VM_RAW_ST(T, ea, val) do { \
    const uint32_t _ea = (uint32_t)(ea); \
    const uint32_t _last = (_ea <= 0xFFFFFFFFu - (uint32_t)(sizeof(T) - 1u)) ? (_ea + (uint32_t)(sizeof(T) - 1u)) : 0xFFFFFFFFu; \
    if (__builtin_expect(ps3_gpu_dirty_pages[_ea >> 12] | ps3_gpu_dirty_pages[_last >> 12], 0)) \
        ps3_gpu_sync_invalidate(_ea, (uint32_t)sizeof(T)); \
    uint8_t* _p = vm_base + _ea; T _v = (val); \
    if (!((uintptr_t)_p & (sizeof(T) - 1))) __atomic_store_n((T*)_p, _v, __ATOMIC_RELAXED); \
    else memcpy(_p, &_v, sizeof(T)); \
} while (0)

/* Force-inline guest loads and raw 128-bit loads without editing the generated
 * ppu_recomp.h: under PGO, Clang otherwise leaves plain `static inline` load
 * helpers out-of-line and outlines their bounds/sync snippets. */
#ifndef PPU_NO_INLINE_LOADS
#undef vm_read8
#undef vm_read16
#undef vm_read32
#undef vm_read64

static inline __attribute__((always_inline)) int ms_vm_read_ok(uint32_t ea, uint32_t n)
{
    ps3_gpu_read_sync(ea, n);
#if defined(__APPLE__)
    return __builtin_expect(MS_VM_INLINE_OK, 1) &&
           ea - 0x10000u <= 0xE0000000u - 0x10000u - n &&
           ea != MS_HLE_INJECT + 0x2008u;
#else
    return __builtin_expect(MS_VM_INLINE_OK, 1) && ea >= 0x10000u && ea < 0xE0000000u &&
           ea != MS_HLE_INJECT + 0x2008u &&
           (ppu_vm_size == 0 || (uint64_t)ea + n <= ppu_vm_size);
#endif
}

static inline __attribute__((always_inline)) uint8_t ms_vm_read8_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ms_vm_read_ok(ea, 1), 1))
        return *(const volatile uint8_t*)(MS_VM_BASE + ea);
    return vm_read8(a);
}
static inline __attribute__((always_inline)) uint16_t ms_vm_read16_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ms_vm_read_ok(ea, 2), 1))
        return __builtin_bswap16(*(const volatile ms_store_u16*)(MS_VM_BASE + ea));
    return vm_read16(a);
}
static inline __attribute__((always_inline)) uint32_t ms_vm_read32_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ms_vm_read_ok(ea, 4), 1))
        return __builtin_bswap32(*(const volatile ms_store_u32*)(MS_VM_BASE + ea));
    return vm_read32(a);
}
static inline __attribute__((always_inline)) uint64_t ms_vm_read64_inl(uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    if (__builtin_expect(ms_vm_read_ok(ea, 8), 1))
        return __builtin_bswap64(*(const volatile ms_store_u64*)(MS_VM_BASE + ea));
    return vm_read64(a);
}

#define vm_read8(a)  ms_vm_read8_inl((a))
#define vm_read16(a) ms_vm_read16_inl((a))
#define vm_read32(a) ms_vm_read32_inl((a))
#define vm_read64(a) ms_vm_read64_inl((a))
#endif

static inline __attribute__((always_inline)) void ms_vm_raw_ld16_inl(void* dst, uint64_t a)
{
    const uint32_t ea = (uint32_t)a;
    ps3_gpu_read_sync(ea, 16u);
    const uint8_t* p = MS_VM_BASE + ea;
    if (__builtin_expect(!((uintptr_t)p & 7u), 1)) {
        uint64_t lo = __atomic_load_n((const uint64_t*)p, __ATOMIC_RELAXED);
        uint64_t hi = __atomic_load_n((const uint64_t*)(p + 8), __ATOMIC_RELAXED);
        memcpy(dst, &lo, 8);
        memcpy((uint8_t*)dst + 8, &hi, 8);
    } else {
        memcpy(dst, p, 16);
    }
}
#define vm_raw_ld16(dst, ea) ms_vm_raw_ld16_inl((dst), (ea))
