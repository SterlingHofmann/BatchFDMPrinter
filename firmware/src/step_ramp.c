#include <errno.h>
#include "step_ramp.h"

#define ACCEL_SLOTS_S2 500U

int step_ramp_init(struct step_ramp *ramp, const uint16_t pulses[STEP_CHANNELS],
                   unsigned int rate)
{
    *ramp = (struct step_ramp){0};
    step_line_init(&ramp->line, pulses);
    unsigned int slots = ramp->line.slots;

    if (!slots || slots > RAMP_MAX_STEPS || pulses[3] ||
        rate < RAMP_MIN_RATE || rate > RAMP_MAX_RATE) {
        return -EINVAL;
    }
    for (int i = 0; i < 3; ++i) {
        if (pulses[i]) {
            ramp->active |= 1U << i;
        }
    }

    /* Mirror intervals between rising edges. Round speed down and period
     * up to stay within the requested rate. */
    unsigned int speed = RAMP_MIN_RATE;
    for (unsigned int i = 0; i < slots / 2; ++i) {
        unsigned int v2 = RAMP_MIN_RATE * RAMP_MIN_RATE + 2 * ACCEL_SLOTS_S2 * i;

        while (speed < rate && (speed + 1) * (speed + 1) <= v2) {
            ++speed;
        }
        ramp->period_us[i] = (1000000U + speed - 1) / speed;
        ramp->period_us[slots - 2 - i] = ramp->period_us[i];
    }
    return 0;
}

int step_ramp_edge(struct step_ramp *ramp, uint8_t blocked,
                   int (*write_steps)(uint8_t mask, bool high))
{
    if (ramp->high) {
        /* Lower every pin raised in this slot before reporting a limit.
         * The next alarm waits only the unused part of the slot period. */
        int ret = write_steps(ramp->high, false);

        if (ret < 0) {
            return ret;
        }
        ramp->high = 0;
        ++ramp->completed;
        if (blocked & ramp->active) {
            return -ECANCELED;
        }
        return ramp->line.remaining ? ramp->period_us[ramp->completed - 1] - RAMP_HIGH_US : 0;
    }
    if (blocked & ramp->active) {
        return -ECANCELED;
    }
    if (!ramp->line.remaining) {
        return 0;
    }
    ramp->high = step_line_next(&ramp->line);
    int ret = write_steps(ramp->high, true);

    return ret < 0 ? ret : RAMP_HIGH_US;
}
