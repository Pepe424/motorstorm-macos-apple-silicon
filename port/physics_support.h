/* Contact support and grid hold above 30 FPS (#358, #441, #425).
 *
 * The retail solver supports a resting vehicle with (N-1)/N of its weight, where
 * N is the queue length ceil(substep * 479.2). 30 FPS gives N = 8 and shorter
 * frames give a smaller N, so the same vehicle settled at another load and height.
 * Support is corrected for N = 2 to 7 (m = N-1 = 1 to 6); m <= 0 || m >= 7 passes
 * through as retail. The grid hold is retail for frames of 1/30 s or longer.
 * MOTORSTORM_RETAIL_PHYSICS_PARITY=1 restores the unmodified retail code. */
#ifndef MOTORSTORM_PHYSICS_SUPPORT_H
#define MOTORSTORM_PHYSICS_SUPPORT_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Only "1" selects retail; any other value keeps the default (docs/GAME-PATCHES.md). */
static inline int motorstorm_retail_physics_requested(const char* v)
{
    return v && strcmp(v, "1") == 0;
}

static inline int motorstorm_physics_fix_enabled(void)
{
    static int state; /* 0 unread, 1 retail, 2 fixed; racing threads store the same value */
    int value = __atomic_load_n(&state, __ATOMIC_RELAXED);
    if (!value) {
        value = motorstorm_retail_physics_requested(getenv("MOTORSTORM_RETAIL_PHYSICS_PARITY")) ? 1 : 2;
        __atomic_store_n(&state, value, __ATOMIC_RELAXED);
    }
    return value == 2;
}

/* Scale for the substep h of an m = N-1 iteration solve: (7/8) * (m+1)/m below
 * the 30 FPS queue length. Constants, because SPU threads round toward zero. */
static inline float motorstorm_support_scale(int32_t m)
{
    static const float scale[7] = {
        1.0f, 0.875f * 2 / 1, 0.875f * 3 / 2, 0.875f * 4 / 3,
        0.875f * 5 / 4, 0.875f * 6 / 5, 0.875f * 7 / 6,
    };
    return m > 0 && m < 7 ? scale[m] : 1.0f;
}

/* Share of vertical velocity kept by the grid hold, which clears it once per
 * frame from 1.0 s to 2.0 s: none at 1/30 s or longer, then rising continuously
 * (a 33.0 ms frame keeps 1%). */
static inline float motorstorm_hold_keep(float timer, float seconds)
{
    if (!(timer >= 1.0f && timer < 2.0f && seconds > 0.0f && isfinite(seconds))) return 0.0f;
    return fmaxf(0.0f, 1.0f - 30.0f * seconds);
}

/* velocity holds the current guest words and input the words retail would store;
 * only Y differs from input. The solver ramps gravity in over 4 micro steps, so
 * the chassis moved 3/8 g * T faster than the velocity read here (measured
 * 3.67 m/s^2 in free flight); T is (1 - keep) / 30. */
static inline void motorstorm_hold_velocity(uint32_t velocity[4], const uint32_t input[4], float keep)
{
    float y;
    memcpy(&y, &velocity[1], sizeof y);
    memcpy(velocity, input, 4 * sizeof *velocity);
    if (!isfinite(y)) return;
    y = keep * (y + 0.375f * 9.81f * (1.0f - keep) / 30.0f);
    memcpy(&velocity[1], &y, sizeof y);
}

#endif
