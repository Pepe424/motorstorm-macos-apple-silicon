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

[[noreturn]] inline void ms_ppu_verify_mismatch(uint32_t pc, const char* reg)
{
    std::fprintf(stderr, "[ppu-liveness] mismatch at guest PC %08X: %s\n", pc, reg);
    std::abort();
}

template<class T>
static inline uint64_t ms_ppu_verify_bits(const T& file, const T& local)
{
    static_assert(sizeof(T) == 8 || sizeof(T) == 16);
    uint64_t a[sizeof(T) / 8], b[sizeof(T) / 8];
    std::memcpy(a, &file, sizeof a);
    std::memcpy(b, &local, sizeof b);
    uint64_t diff = a[0] ^ b[0];
    if constexpr (sizeof(T) == 16)
        diff |= a[1] ^ b[1];
    return diff;
}

static inline void ms_ppu_poison_fpr(double& file)
{
    const uint64_t bits = 0x7FF8DEADDEADDEADULL;
    std::memcpy(&file, &bits, sizeof bits);
}

template<class T>
static inline void ms_ppu_poison_vr(T& file, const T& local)
{
    static_assert(sizeof(T) == 16);
    uint64_t bits[2];
    std::memcpy(bits, &local, sizeof bits);
    for (auto& half : bits)
        half ^= 0xDEADDEADDEADDEADULL;
    std::memcpy(&file, bits, sizeof bits);
}

#define PPU_NV_XF(n) ms_ppu_verify_bits(ctx->fpr[n], f##n)
#define PPU_NV_XV(n) ms_ppu_verify_bits(ctx->vr[n], v##n)
#define PPU_NV_CHECK_G(pc, n) do { \
    if (ctx->gpr[n] != r##n) ms_ppu_verify_mismatch(pc, "r" #n); \
} while (0)
#define PPU_NV_POISON_G(n) (ctx->gpr[n] = r##n ^ 0xDEADDEADDEADDEADULL)
#define PPU_NV_POISON_F(n) ms_ppu_poison_fpr(ctx->fpr[n])
#define PPU_NV_POISON_V(n) ms_ppu_poison_vr(ctx->vr[n], v##n)
#define PPU_NV_POISON_S(reg) (ctx->reg = reg ^ 0xDEADDEADDEADDEADULL)
// Invert the intended bits, including when the file already holds stale bits.
#define PPU_NV_POISON_BITS(file, mask, value) ((file) = ((file) & ~(mask)) | ((value) ^ (mask)))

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
