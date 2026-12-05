#pragma once
#include <cstdlib>
#include <cstdio>

// One immutable process-wide choice. Restart after changing the launch
// environment; no per-instruction flag loads, allocation or logging.
inline bool ms_ppu_locals_enabled()
{
    static const bool enabled = [] {
        const char* value = std::getenv("MOTORSTORM_PPU_LOCALS");
        const bool active = value && value[0] == '1';
        std::fprintf(stderr, "[ppu-locals] four-function pilot %s\n",
                     active ? "enabled" : "original");
        return active;
    }();
    return enabled;
}

// Guest stack (r1-relative) accesses for specialize_ppu_locals.py --all. The
// stack is thread-private guest RAM: never GPU-written, never an SPU
// reservation target or MMIO, and always inside the backed arena. Plain
// byte-swapped accesses skip the GPU-dirty, bounds and store-watch checks.
#include <cstdint>
#include <cstring>
#include "ppu_const_globals.h"
#define MS_STACK_RW(N, T, SWAP) \
    static inline T vm_stack_read##N(uint64_t a) \
    { T v; std::memcpy(&v, MS_VM_BASE + (uint32_t)a, sizeof v); return SWAP(v); } \
    static inline void vm_stack_write##N(uint64_t a, T v) \
    { v = SWAP(v); std::memcpy(MS_VM_BASE + (uint32_t)a, &v, sizeof v); }
#define MS_NO_SWAP(v) (v)
MS_STACK_RW(8, uint8_t, MS_NO_SWAP)
MS_STACK_RW(16, uint16_t, __builtin_bswap16)
MS_STACK_RW(32, uint32_t, __builtin_bswap32)
MS_STACK_RW(64, uint64_t, __builtin_bswap64)
#undef MS_STACK_RW
#undef MS_NO_SWAP
