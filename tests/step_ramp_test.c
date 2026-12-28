#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include "step_ramp.h"

static uint8_t pins;
static unsigned int counts[STEP_CHANNELS];

static int record(uint8_t mask, bool high)
{
    assert(mask && !(mask & 8));
    assert(high ? !pins : pins == mask);
    pins = high ? mask : 0;
    for (int i = 0; i < STEP_CHANNELS; ++i) {
        counts[i] += (pins >> i) & 1;
    }
    return 0;
}

static int fail(uint8_t mask, bool high)
{
    (void)mask;
    (void)high;
    return -EIO;
}

static void check(unsigned int n, unsigned int rate)
{
    struct step_ramp r;
    uint16_t pulses[] = {n / 3, n, n / 2, 0};

    assert(step_ramp_init(&r, pulses, rate) == 0);
    for (int i = 0; i < STEP_CHANNELS; ++i) {
        counts[i] = 0;
    }
    for (unsigned int i = 0; i < n; ++i) {
        assert(step_ramp_edge(&r, 0, record) == 1000);
        int low = step_ramp_edge(&r, 0, record);

        assert(!pins && r.completed == i + 1);
        if (i + 1 == n) {
            assert(low == 0);
            break;
        }
        /* Measure from the nearer end of the n-1 intervals and verify
         * the period is the smallest whole number of us at this speed. */
        unsigned int depth = i < n - 2 - i ? i : n - 2 - i;
        unsigned int v = 20;

        while (v < rate && (v + 1) * (v + 1) <= 400 + 1000 * depth) {
            ++v;
        }
        assert(low > 0);
        assert((low + 1000) * v >= 1000000);
        assert((low + 999) * v < 1000000);
    }
    assert(step_ramp_edge(&r, 0, record) == 0);
    for (int i = 0; i < STEP_CHANNELS; ++i) {
        assert(counts[i] == pulses[i]);
    }
}

int main(void)
{
    struct step_ramp r;
    uint16_t pulses[] = {64, 1, 0, 0};

    for (unsigned int n = 1; n <= 64; ++n) {
        for (unsigned int rate = 20; rate <= 160; ++rate) {
            check(n, rate);
        }
    }
    assert(step_ramp_init(&r, pulses, 19) == -EINVAL);
    assert(step_ramp_init(&r, pulses, 161) == -EINVAL);
    assert(step_ramp_init(&r, (uint16_t[]){0,0,0,0}, 80) == -EINVAL);
    assert(step_ramp_init(&r, (uint16_t[]){0,0,65,0}, 80) == -EINVAL);
    assert(step_ramp_init(&r, (uint16_t[]){1,0,0,1}, 80) == -EINVAL);

    /* Y participates even on slots where only X pulses. Ignore idle Z. */
    for (int edge = 0; edge < 128; ++edge) {
        assert(step_ramp_init(&r, pulses, 80) == 0);
        for (int i = 0; i < edge; ++i) {
            assert(step_ramp_edge(&r, 4, record) > 0);
        }
        assert(step_ramp_edge(&r, 2, record) == -ECANCELED);
        assert(!pins && r.completed == (edge + 1) / 2);
    }
    assert(step_ramp_init(&r, pulses, 80) == 0);
    assert(step_ramp_edge(&r, 0, fail) == -EIO);
    assert(step_ramp_init(&r, pulses, 80) == 0);
    assert(step_ramp_edge(&r, 0, record) > 0);
    assert(step_ramp_edge(&r, 0, fail) == -EIO);
    assert(!r.completed);
    puts("Passed 9024 ramp profiles, 128 limit interruptions and fault checks.");
}
