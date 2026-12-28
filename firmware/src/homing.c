#include <errno.h>
#include "geometry.h"
#include "homing.h"

#define SEEK_PERIOD_US 50000
#define LATCH_PERIOD_US 100000
#define CONFIRM_INTERVAL_US 10000
#define CONFIRM_SAMPLES 3
#define XYZ_MASK 0x07

bool home_away(enum home_phase phase)
{
    return phase == BACKOFF || phase == RELEASE;
}

int home_edge(struct home_cycle *cycle, int input, uint8_t mask,
              int (*write_steps)(uint8_t mask, bool high))
{
    if (cycle->phase >= HOME_DONE) {
        return -EINVAL;
    }
    if (cycle->high) {
        /* Finish the pulse even if the input read failed during STEP high. */
        int ret = write_steps(mask, false);

        if (ret < 0) {
            return ret;
        }
        cycle->high = false;
        ++cycle->pulses;
        if (input < 0) {
            return input;
        }
        int period_us = cycle->phase == LATCH ? LATCH_PERIOD_US : SEEK_PERIOD_US;
        return period_us - RAMP_HIGH_US;
    }
    if (input < 0) {
        return input;
    }
    /* Seek and latch wait for an open NC switch. Moving away must close it. */
    bool expect_open = !home_away(cycle->phase);
    if (input == expect_open) {
        if (++cycle->matches < CONFIRM_SAMPLES) {
            return CONFIRM_INTERVAL_US;
        }
        cycle->matches = 0;
        cycle->pulses = 0;
        ++cycle->phase;
        return 0;
    }
    cycle->matches = 0;
    if (cycle->pulses >= RAMP_MAX_STEPS) {
        return -ERANGE;
    }
    int ret = write_steps(mask, true);

    if (ret < 0) {
        return ret;
    }
    cycle->high = true;
    return RAMP_HIGH_US;
}

int scope_plan(const struct scope_position *start, const uint32_t um[3],
               struct scope_move *move)
{
    if (start->known != XYZ_MASK) {
        return -EACCES;
    }
    *move = (struct scope_move){.target = *start};
    for (int i = 0; i < 3; ++i) {
        if (!xyz[i].steps_per_mm || um[i] > xyz[i].travel_mm * 1000U) {
            return -ERANGE;
        }
        /* Check travel before rounding so even a small overrun is rejected. */
        uint32_t end = ((uint64_t)um[i] * xyz[i].steps_per_mm + 500) / 1000;
        uint32_t pos = start->steps[i];
        uint32_t count = end > pos ? end - pos : pos - end;

        if (count > RAMP_MAX_STEPS) {
            return -E2BIG;
        }
        if (end > pos) {
            move->directions |= 1U << i;
        }
        move->pulses[i] = count;
        move->target.steps[i] = end;
    }
    return 0;
}
