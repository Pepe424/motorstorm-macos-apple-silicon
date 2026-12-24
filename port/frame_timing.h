#ifndef MOTORSTORM_FRAME_TIMING_H
#define MOTORSTORM_FRAME_TIMING_H

#include <stdint.h>

#define MOTORSTORM_MIN_RAW_RACE_FRAME_US 2000
#define MOTORSTORM_MAX_RAW_RACE_FRAME_US 50000
#define MOTORSTORM_MAX_RACE_FRAME_US 34000
#define MOTORSTORM_RACE_GAP_RESET_FLIPS 8
#define MOTORSTORM_RACE_GAP_RESET_NS 500000000ll

static inline int motorstorm_should_reset_race_ema(unsigned df, int64_t elapsed_ns)
{
    return df > MOTORSTORM_RACE_GAP_RESET_FLIPS || elapsed_ns > MOTORSTORM_RACE_GAP_RESET_NS;
}

static inline int64_t motorstorm_bound_raw_race_us(int64_t us)
{
    if (us < MOTORSTORM_MIN_RAW_RACE_FRAME_US) return MOTORSTORM_MIN_RAW_RACE_FRAME_US;
    return us > MOTORSTORM_MAX_RAW_RACE_FRAME_US ? MOTORSTORM_MAX_RAW_RACE_FRAME_US : us;
}

static inline int64_t motorstorm_ema_race_us(int64_t prev_smooth_us, int64_t raw_us)
{
    return prev_smooth_us ? prev_smooth_us + (raw_us - prev_smooth_us) / 8 : raw_us;
}

static inline int64_t motorstorm_bound_race_frame_us(int64_t measured_us)
{
    return measured_us > MOTORSTORM_MAX_RACE_FRAME_US ? MOTORSTORM_MAX_RACE_FRAME_US : measured_us;
}

static inline float motorstorm_scale_frame_step(int64_t real_us, int64_t nominal_us, float min_scale)
{
    int64_t diff = real_us - nominal_us;
    if (diff < 0) diff = -diff;
    if (!real_us || diff <= 300) return 1.0f;
    const int64_t bounded_us = motorstorm_bound_race_frame_us(real_us);
    const double scale = (double)bounded_us / (double)nominal_us;
    return scale < (double)min_scale ? min_scale : (float)scale;
}

/* Vblanks per frame for 60 FPS menus at a guest vblank period (0: unknown).
 * Only computed when menu pacing is on; a result <= the race interval keeps it. */
static inline uint32_t motorstorm_menu_vblanks(int64_t vblank_period_ns)
{
    return vblank_period_ns > 0 ? (uint32_t)(1e9 / 60.0 / (double)vblank_period_ns + 0.5) : 0;
}

/* Boost first-window count (vehicle +0x450) on the guest simulation clock.
 * The guest seeds N = trunc(seconds * rate) and debits one per update; this
 * keeps the count but debits one per 1e6/rate us of simulation time instead. */
#define MOTORSTORM_BOOST_TICK_US 33333 /* retail 30 Hz clock step */

typedef struct {
    int64_t first_us; /* simulation clock at the window's first debit */
    int32_t seed;     /* guest count at that debit */
    int32_t count;    /* count last published; 0 = unarmed */
    int32_t tick_us;  /* simulation time per count; 0 = retail 30 Hz */
} motorstorm_boost_window;

/* Every guest store to +0x450; seeds pass the integer rate's operands. */
static inline void motorstorm_boost_window_reset(motorstorm_boost_window* w, uint32_t rate_num, uint32_t rate_den)
{
    const uint32_t rate = rate_den ? rate_num / rate_den : 0;
    w->count = 0;
    w->tick_us = rate && rate <= 1000000u ? (int32_t)(1000000u / rate) : 0;
}

/* Replaces the guest's count - 1 for a positive count at simulation time now_us. */
static inline int32_t motorstorm_boost_window_step(motorstorm_boost_window* w, int32_t count, int64_t now_us)
{
    if (count != w->count) { /* a count this window did not publish: debit 1 now */
        w->first_us = now_us;
        w->seed = count;
    }
    const int64_t tick_us = w->tick_us ? w->tick_us : MOTORSTORM_BOOST_TICK_US;
    const int64_t elapsed_us = now_us > w->first_us ? now_us - w->first_us : 0;
    int64_t next = (int64_t)w->seed - 1 - elapsed_us / tick_us;
    if (next < 0) next = 0;
    if (next > count) next = count; /* never count up on a clock rewind */
    w->count = (int32_t)next;
    return w->count;
}

#endif
