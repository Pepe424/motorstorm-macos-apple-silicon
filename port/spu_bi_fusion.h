#pragma once
#include <TargetConditionals.h>
#if !TARGET_OS_IPHONE
/* Guard for fused constant-target `bi` edges (tools/specialize_spu_bi.py).
 * MS_BI_IMAGE and MS_BI_HEADER_* come from the overlay registration. */
#include "spu_job_merge.h"
#include <string.h>

/* 1 only when spu_indirect_branch would select this same module and change no
 * other state. Otherwise the caller queues spu_indirect_branch as before.
 * No task entry or task ELF is registered for this image, so resident_task
 * stays 0 once it is 0. SPU_IBCOV, SPU_POLLTRACE and SPU_JOBTRACE do not see
 * fused hops. */
static inline __attribute__((always_inline)) int ms_bi_hop(spu_context* ctx)
{
    uint64_t header[2];
    memcpy(header, ctx->ls + 0x4000, sizeof header);
    if (ctx->image_id != 900 ||                         /* WWS policy only */
        ctx->irq_saved ||                               /* bi may complete an iret */
        ctx->resident_task || ctx->resident_ovl != MS_BI_IMAGE ||
        header[0] != MS_BI_HEADER_LO || header[1] != MS_BI_HEADER_HI ||
        (ctx->gpr[0]._u32[0] & SPU_LS_MASK) == 0x30A8)  /* job-start trace point */
        return 0;
    for (unsigned i = 0; i < 4; ++i)                    /* a code span outranks the overlay */
        if (ctx->resident_code[i].image_id &&
            (uint32_t)ctx->pc - ctx->resident_code[i].lsa < ctx->resident_code[i].size)
            return 0;
    return ms_job_merge_hop(ctx);                       /* policy, hooks, pending events */
}
#else
#error "SPU bi fusion is macOS-only"
#endif
