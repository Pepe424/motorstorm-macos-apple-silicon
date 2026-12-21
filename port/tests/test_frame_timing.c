#include "../frame_timing.h"

#include <assert.h>
#include <math.h>

static void check_ema(int64_t first_us, int64_t second_us, int64_t mean_us)
{
    int64_t smooth_us = 0;
    int64_t total_us = 0;
    for (int i = 0; i < 1200; ++i) {
        const int64_t raw_us = motorstorm_bound_raw_race_us(i % 2 ? second_us : first_us);
        smooth_us = motorstorm_ema_race_us(smooth_us, raw_us);
        if (i >= 1000) total_us += motorstorm_bound_race_frame_us(smooth_us);
    }
    assert(total_us / 200 == mean_us);
}

static void check_scale(int64_t real_us, int64_t nominal_us, float floor, float expected)
{
    assert(fabsf(motorstorm_scale_frame_step(real_us, nominal_us, floor) - expected) < 0.000001f);
}

int main(void)
{
    assert(!motorstorm_should_reset_race_ema(1, 16683000));
    assert(!motorstorm_should_reset_race_ema(2, 33366000));
    assert(!motorstorm_should_reset_race_ema(3, 100000000));
    assert(!motorstorm_should_reset_race_ema(8, 500000000));
    assert(motorstorm_should_reset_race_ema(2, 600000000));
    assert(motorstorm_should_reset_race_ema(9, 150000000));

    check_ema(32400, 34333, 33366);
    check_ema(25025, 41708, 33365);
    check_ema(33366, 33367, 33366);

    const int64_t slow_frames[] = {50000, 66667, 90000};
    for (unsigned i = 0; i < sizeof(slow_frames) / sizeof(slow_frames[0]); ++i) {
        const int64_t raw_us = motorstorm_bound_raw_race_us(slow_frames[i]);
        assert(raw_us == 50000);
        assert(motorstorm_bound_race_frame_us(raw_us) == 34000);
    }
    assert(motorstorm_bound_raw_race_us(1999) == 2000);
    assert(motorstorm_bound_race_frame_us(33367) == 33367);

    assert(motorstorm_scale_frame_step(0, 16683, 0.25f) == 1.0f);
    assert(motorstorm_scale_frame_step(16383, 16683, 0.25f) == 1.0f);
    assert(motorstorm_scale_frame_step(16983, 16683, 0.25f) == 1.0f);
    check_scale(8342, 16683, 0.25f, 8342.0f / 16683.0f);
    assert(motorstorm_scale_frame_step(2000, 16683, 0.25f) == 0.25f);
    check_scale(50000, 16683, 0.25f, 34000.0f / 16683.0f);

    assert(motorstorm_scale_frame_step(0, 33367, 0.125f) == 1.0f);
    assert(motorstorm_scale_frame_step(33067, 33367, 0.125f) == 1.0f);
    assert(motorstorm_scale_frame_step(33667, 33367, 0.125f) == 1.0f);
    check_scale(16683, 33367, 0.125f, 16683.0f / 33367.0f);
    check_scale(8342, 33367, 0.125f, 8342.0f / 33367.0f);
    assert(motorstorm_scale_frame_step(2000, 33367, 0.125f) == 0.125f);
    check_scale(50000, 33367, 0.125f, 34000.0f / 33367.0f);
    return 0;
}
