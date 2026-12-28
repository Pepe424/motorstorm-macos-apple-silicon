#include "../physics_support.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

static uint32_t bits(float value)
{
    uint32_t word;
    memcpy(&word, &value, sizeof word);
    return word;
}

static void test_parity_value(void)
{
    const char* fixed[] = {NULL, "", "0", "1junk", "2", "-1"};
    for (size_t i = 0; i < sizeof fixed / sizeof *fixed; i++) assert(!motorstorm_retail_physics_requested(fixed[i]));
    assert(motorstorm_retail_physics_requested("1"));
}

static void test_support_scale(void)
{
    assert(motorstorm_support_scale(-1) == 1.0f && motorstorm_support_scale(INT32_MIN) == 1.0f);
    assert(motorstorm_support_scale(0) == 1.0f);
    for (int m = 1; m < 7; m++) {
        const float scale = motorstorm_support_scale(m);
        /* The solver supports m/(m+1); the scaled substep must give the 30 FPS 7/8. */
        assert(scale > 1.0f && fabsf(scale * m / (m + 1) - 0.875f) < 1e-6f);
    }
    /* N = 2, 3, 4, 5 */
    assert(motorstorm_support_scale(1) == 1.75f && motorstorm_support_scale(2) == 1.3125f);
    assert(fabsf(motorstorm_support_scale(3) - 1.1666666f) < 1e-6f && motorstorm_support_scale(4) == 1.09375f);
    /* N = 8 and 9 are the 30 FPS lengths, and longer queues stay retail. */
    for (int m = 7; m <= 9; m++) assert(motorstorm_support_scale(m) == 1.0f);
    assert(motorstorm_support_scale(INT32_MAX) == 1.0f);
}

static void test_hold_keep(void)
{
    const float t60 = 1.0f / 60;
    assert(motorstorm_hold_keep(nextafterf(1.0f, 0.0f), t60) == 0.0f);
    assert(fabsf(motorstorm_hold_keep(1.0f, t60) - 0.5f) < 1e-6f);
    assert(fabsf(motorstorm_hold_keep(nextafterf(2.0f, 0.0f), t60) - 0.5f) < 1e-6f);
    assert(motorstorm_hold_keep(2.0f, t60) == 0.0f);
    assert(motorstorm_hold_keep(NAN, t60) == 0.0f && motorstorm_hold_keep(-1.0f, t60) == 0.0f);
    assert(fabsf(motorstorm_hold_keep(1.5f, 1.0f / 120) - 0.75f) < 1e-6f);
    assert(motorstorm_hold_keep(1.5f, 1.0f / 30) == 0.0f);
    assert(motorstorm_hold_keep(1.5f, 0.040f) == 0.0f && motorstorm_hold_keep(1.5f, 1.0f / 20) == 0.0f);
    assert(motorstorm_hold_keep(1.5f, 0.0330f) < 0.0101f); /* 30 FPS jitter keeps at most 1% */
    const float invalid[] = {0.0f, -0.0f, -t60, INFINITY, -INFINITY, NAN};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; i++)
        assert(motorstorm_hold_keep(1.5f, invalid[i]) == 0.0f);
}

static void test_hold_velocity(void)
{
    const uint32_t input[4] = {bits(-0.0f), bits(0.25f), 0x12345678u, 0xFFFFFFFFu};
    const float current[] = {-0.327f, 2.0f, 0.0f};
    const float ramp = 0.375f * 9.81f * 0.7f / 30.0f; /* 3/8 g over the T that keeps 0.3 */
    for (size_t i = 0; i < 3; i++) {
        uint32_t velocity[4] = {bits(7.0f), bits(current[i]), bits(9.0f), bits(1.0f)};
        motorstorm_hold_velocity(velocity, input, 0.3f);
        float y;
        memcpy(&y, &velocity[1], sizeof y);
        assert(fabsf(y - 0.3f * (current[i] + ramp)) < 1e-6f);
        assert(velocity[0] == input[0] && velocity[2] == input[2] && velocity[3] == input[3]);
    }
    const float nonfinite[] = {INFINITY, -INFINITY, NAN};
    for (size_t i = 0; i < 3; i++) {
        uint32_t velocity[4] = {bits(7.0f), bits(nonfinite[i]), bits(9.0f), bits(1.0f)};
        motorstorm_hold_velocity(velocity, input, 0.5f);
        assert(!memcmp(velocity, input, sizeof input));
    }
}

/* Creep over the hold window with the solver's gravity ramp (the chassis moves 3/8 g * T
 * faster than its end velocity): the same at every frame rate, also with jitter. */
static void test_hold_creep(void)
{
    const uint32_t zero[4] = {0};
    for (int pass = 0; pass < 4; pass++) {
        float y = 0.0f;
        double fall = 0.0, elapsed = 0.0;
        for (int i = 0; elapsed < 0.9; i++) {
            const float t = pass == 0 ? 1.0f / 30 : pass == 1 ? 1.0f / 60 : pass == 2 ? 1.0f / 120
                                      : (i & 1 ? 0.012f : 0.0213f);
            uint32_t velocity[4] = {0, bits(y), 0, 0};
            motorstorm_hold_velocity(velocity, zero, motorstorm_hold_keep(1.0f + (float)elapsed, t));
            memcpy(&y, &velocity[1], sizeof y);
            y -= 9.81f * t;
            fall += (y + 0.375f * 9.81f * t) * t;
            elapsed += t;
        }
        assert(fabs(fall / elapsed + 0.625 * 9.81 / 30) < 0.06 * 0.625 * 9.81 / 30);
    }
}

int main(int argc, char** argv)
{
    if (argc > 1) return motorstorm_physics_fix_enabled(); /* the toggle is read once per process */
    test_parity_value();
    test_support_scale();
    test_hold_keep();
    test_hold_velocity();
    test_hold_creep();
    puts("PASS physics parity value, support scale, hold keep and hold velocity");
    return 0;
}
