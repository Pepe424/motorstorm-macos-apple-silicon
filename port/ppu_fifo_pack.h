#pragma once

#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE

#include "vm.h"
#include "vm_watch.h"
#include <cstdlib>
#include <cstring>

static inline bool ms_fifo_disjoint(uint32_t a, uint32_t size_a, uint32_t b, uint32_t size_b)
{
    return a < b ? b - a >= size_a : a - b >= size_b;
}

static inline bool ms_fifo_pack(ppu_context* ctx, const ppu_mm& _mm)
{
    static const bool enabled = [] {
        const char* value = std::getenv("MOTORSTORM_FIFO_PACK");
        return !value || std::strcmp(value, "0") != 0;
    }();
    if (!enabled) return false;

    constexpr uint32_t payload = 0x80, packet = 0x88, control = 16;
    const uint64_t src_ea = ctx->gpr[6], dst_ea = ctx->gpr[7], fifo_ea = ctx->gpr[3];
    // This call site is the main PPU's vertex-constant producer. Its context
    // window is reserved by the lift before entry and published by a later PUT.
    if (ctx->thread_id != 1 || ctx->lr != 0x00D1F054 ||
        (src_ea | dst_ea | fifo_ea) > UINT32_MAX || ((src_ea | dst_ea | fifo_ea) & 3))
        return false;
    const uint32_t src = src_ea, dst = dst_ea, fifo = fifo_ea;
    const uint32_t last_src = src + payload - 1, last_dst = dst + packet - 1;
    if (!vm_mm_in(_mm.ld_span, src, payload) || !vm_mm_in(_mm.st_span, dst, packet) ||
        !vm_mm_in(_mm.ld_span, fifo, control) ||
        ((src ^ last_src) | (dst ^ last_dst) | (fifo ^ (fifo + control - 1))) >= 4096 ||
        !ms_fifo_disjoint(src, payload, dst, packet) ||
        !ms_fifo_disjoint(fifo, control, src, payload) ||
        !ms_fifo_disjoint(fifo, control, dst, packet))
        return false;

    // Restrict bulk access to flat main/RSX RAM, outside the HLE window
    // (including PUT, GET, REF, labels, and the IO mapping tables).
    const uint32_t inject = _mm.put - 0x2000u;
    if (last_src >= VM_RSX_BASE + VM_RSX_SIZE || last_dst >= VM_RSX_BASE + VM_RSX_SIZE ||
        fifo + control > VM_RSX_BASE + VM_RSX_SIZE ||
        !ms_fifo_disjoint(src, payload, inject, VM_HLE_INJECT_SIZE) ||
        !ms_fifo_disjoint(dst, packet, inject, VM_HLE_INJECT_SIZE) ||
        !ms_fifo_disjoint(fifo, control, inject, VM_HLE_INJECT_SIZE) || vm_watch_active())
        return false;

    // GPU tracking can start on a previously clean page. Hold its registration
    // lock through the clean check and copy.
    ps3_gpu_push_lock();
    if (vm_mm_gpu_flags(src, fifo) || !vm_mm_st_clean(src, last_src) ||
        !vm_mm_st_clean(last_src, last_src) || !vm_mm_st_clean(dst, last_dst) ||
        !vm_mm_st_clean(dst + 127, last_dst) || !vm_mm_st_clean(last_dst, last_dst)) {
        ps3_gpu_push_unlock();
        return false;
    }
    const auto* const bounds = reinterpret_cast<const uint32_t*>(_mm.vb + fifo);
    const uint32_t begin = __builtin_bswap32(__atomic_load_n(bounds, __ATOMIC_RELAXED));
    const uint32_t limit = __builtin_bswap32(__atomic_load_n(bounds + 1, __ATOMIC_RELAXED));
    const uint32_t current = __builtin_bswap32(__atomic_load_n(bounds + 2, __ATOMIC_RELAXED));
    if (begin > current || current > dst || dst + packet > limit ||
        !vm_mm_in(_mm.st_span, begin, limit - begin) ||
        !ms_fifo_disjoint(src, payload, begin, limit - begin)) {
        ps3_gpu_push_unlock();
        return false;
    }

    uint8_t* const bytes = _mm.vb + dst + 8;
    memcpy(bytes, _mm.vb + src, payload);
    uint32_t last[4];
    memcpy(last, bytes + payload - sizeof(last), sizeof(last));
    ps3_gpu_push_unlock();

    // A late SPU reservation can make vm_write32 take a lock-line stripe.
    ctx->gpr[8] = 0x00841EFC;
    vm_write32(dst, ctx->gpr[8]);
    vm_write32(dst + 4, ctx->gpr[4]);

    ctx->gpr[0] = __builtin_bswap32(last[0]);
    ctx->gpr[9] = __builtin_bswap32(last[1]);
    ctx->gpr[11] = __builtin_bswap32(last[2]);
    ctx->gpr[10] = __builtin_bswap32(last[3]);
    ctx->gpr[4] += 8;
    ctx->gpr[6] += payload;
    ctx->gpr[7] += packet;
    return true;
}

#endif
