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

/* Drives a seeded window like 003B9528: debit while the guest count is positive.
 * Returns the simulation time with the boost multiplier (positive count after debit). */
static int64_t boost_window_span(int32_t seed, uint32_t rate, int64_t start_us, const int64_t* steps, int nsteps)
{
    motorstorm_boost_window w = {0};
    motorstorm_boost_window_reset(&w, rate * 7u, 7u);
    int32_t count = seed, zeros = 0, prev = seed;
    int64_t now = start_us, boosted = 0;
    for (int i = 0; count > 0; ++i) {
        count = motorstorm_boost_window_step(&w, count, now);
        assert(count <= prev && count >= 0);
        prev = count;
        zeros += count == 0;
        const int64_t dt = steps[i % nsteps];
        if (count > 0) boosted += dt; /* the next heat interval uses the 2x multiplier */
        now += dt;
    }
    assert(zeros == 1);
    return boosted;
}

static void check_boost_windows(void)
{
    /* Retail 30 Hz: seed 15 reaches zero after 14 debits, 466,662 us after the first. */
    const int64_t s30[] = {33333}, s60[] = {16667, 16666}, s120[] = {8333, 8334, 8333},
                  s5994[] = {16683}, s2997[] = {33366}, jitter[] = {16100, 17300, 15900, 18100, 16300};
    assert(boost_window_span(15, 30, 96446815, s30, 1) == 466662);
    const int64_t* rates[] = {s60, s120, s5994, s2997, jitter};
    const int counts[] = {2, 3, 1, 1, 5};
    for (int i = 0; i < 5; ++i) {
        const int64_t span = boost_window_span(15, 30, 1000003, rates[i], counts[i]);
        assert(span >= 466662 && span < 466662 + 18200); /* within one update of retail */
    }
    assert(boost_window_span(1, 30, 0, s60, 2) == 0); /* N=1 expires on its first debit */

    /* Reported counts stay retail 30 Hz units for the HUD and diagnostics. */
    motorstorm_boost_window w = {0};
    motorstorm_boost_window_reset(&w, 30, 1);
    assert(motorstorm_boost_window_step(&w, 15, 1000) == 14);
    assert(motorstorm_boost_window_step(&w, 14, 1000) == 14);          /* paused clock */
    assert(motorstorm_boost_window_step(&w, 14, 1000 + 33332) == 14);
    assert(motorstorm_boost_window_step(&w, 14, 1000 + 33333) == 13);
    assert(motorstorm_boost_window_step(&w, 13, 500) == 13);           /* rewind never counts up */
    assert(motorstorm_boost_window_step(&w, 13, 1000 + 10 * 33333) == 4);

    /* A store (seed, clear or reset) rearms even when the new count equals the old one. */
    motorstorm_boost_window_reset(&w, 30, 1);
    assert(w.count == 0 && w.tick_us == 33333);
    assert(motorstorm_boost_window_step(&w, 4, 9000000) == 3);
    /* An unhooked writer that changes the count also rearms. */
    assert(motorstorm_boost_window_step(&w, 9, 9000001) == 8);
    assert(motorstorm_boost_window_step(&w, 8, 9000001 + 8 * 33333) == 0);
    assert(w.count == 0);

    /* The seed's integer rate sets the unit; a zero divisor or rate falls back to retail 30 Hz. */
    motorstorm_boost_window_reset(&w, 61, 1);
    assert(w.tick_us == 1000000 / 61);
    motorstorm_boost_window_reset(&w, 30, 0);
    assert(w.tick_us == 0);
    assert(motorstorm_boost_window_step(&w, 2, 0) == 1);
    assert(motorstorm_boost_window_step(&w, 1, 33333) == 0);
    const int64_t span60 = boost_window_span(30, 60, 0, s120, 3); /* 29 debits of 16,666 us */
    assert(span60 >= 29 * 16666 && span60 < 29 * 16666 + 8334);

    /* Vehicles keep independent windows. */
    motorstorm_boost_window a = {0}, b = {0};
    motorstorm_boost_window_reset(&a, 30, 1);
    motorstorm_boost_window_reset(&b, 30, 1);
    assert(motorstorm_boost_window_step(&a, 15, 0) == 14);
    assert(motorstorm_boost_window_step(&b, 15, 200000) == 14);
    assert(motorstorm_boost_window_step(&a, 14, 200000) == 8);
    assert(motorstorm_boost_window_step(&b, 14, 200000) == 14);
}

int main(void)
{
    check_boost_windows();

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

    /* Menu pacing (#105): 60 FPS menu interval per preset vblank rate. With
     * pacing on, the guest gets max(menu, race=2) outside a race; default 60
     * FPS (119.88 Hz) writes 2 either way, as with pacing off. */
    static const struct { double hz; uint32_t menu; } menus[] = {
        {59.94, 1}, {119.88, 2}, {120, 2}, {180, 3}, {240, 4}, {288, 5}, {480, 8}, {1000, 17}};
    for (unsigned i = 0; i < sizeof(menus) / sizeof(menus[0]); ++i)
        assert(motorstorm_menu_vblanks((int64_t)(1e9 / menus[i].hz)) == menus[i].menu);
    assert(motorstorm_menu_vblanks(0) == 0 && motorstorm_menu_vblanks(-1) == 0);
    return 0;
}
