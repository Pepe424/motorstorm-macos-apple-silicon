#include "spu_thread_rtz.h"
#if defined(__aarch64__) && defined(__ARM_NEON)
#include "spu_float_scope.h"

/* Launch-time A/B switch. The original integer fallback stays in the binary.
 * This is read before SPU execution, never on the arithmetic hot path. */
int ms_spu_wide_rtz = 1;
__attribute__((constructor)) static void ms_spu_wide_configure(void)
{
    const char* value = getenv("MOTORSTORM_SPU_WIDE_RTZ");
    ms_spu_wide_rtz = !value || strcmp(value, "0");
}

MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fa(
    uint32x4_t result, uint32x4_t valid, uint32x4_t av, uint32x4_t bv)
{
    return vbslq_u32(valid, result, ms_spu_wide_op(av, bv, av, 0));
}

MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fm(
    uint32x4_t result, uint32x4_t valid, uint32x4_t av, uint32x4_t bv)
{
    return vbslq_u32(valid, result, ms_spu_wide_op(av, bv, av, 1));
}

MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fma(
    uint32x4_t result, uint32x4_t valid, uint32x4_t av, uint32x4_t bv, uint32x4_t cv)
{
    return vbslq_u32(valid, result, ms_spu_wide_op(av, bv, cv, 2));
}

MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fms(
    uint32x4_t result, uint32x4_t valid, uint32x4_t av, uint32x4_t bv, uint32x4_t cv)
{
    return vbslq_u32(valid, result, ms_spu_wide_op(av, bv, cv, 3));
}

MS_SPU_WIDE_FIX_ATTR uint32x4_t ms_spu_wide_fix_fnms(
    uint32x4_t result, uint32x4_t valid, uint32x4_t av, uint32x4_t bv, uint32x4_t cv)
{
    return vbslq_u32(valid, result, ms_spu_wide_op(av, bv, cv, 4));
}

uint32x4_t ms_spu_wide_fix_vector(uint32x4_t result, uint32x4_t valid,
                                  uint32x4_t av, uint32x4_t bv, uint32x4_t cv, unsigned op)
{
    return op == 0 ? ms_spu_wide_fix_fa(result, valid, av, bv) :
           op == 1 ? ms_spu_wide_fix_fm(result, valid, av, bv) :
           op == 2 ? ms_spu_wide_fix_fma(result, valid, av, bv, cv) :
           op == 3 ? ms_spu_wide_fix_fms(result, valid, av, bv, cv) :
                     ms_spu_wide_fix_fnms(result, valid, av, bv, cv);
}

static _Thread_local int ms_spu_rtz_depth;
static _Thread_local uint64_t ms_spu_rtz_saved;

void ms_spu_exec_enter(void)
{
    if (ms_spu_rtz_depth++) return;
    ms_spu_rtz_saved = ms_rtz_enter();
}

void ms_spu_exec_leave(void)
{
    if (--ms_spu_rtz_depth) return;
    ms_rtz_leave(ms_spu_rtz_saved);
}
#endif
