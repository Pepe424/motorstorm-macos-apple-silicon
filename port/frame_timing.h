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

#endif
