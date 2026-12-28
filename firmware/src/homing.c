#include <errno.h>
#include "geometry.h"
#include "homing.h"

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
        int ret = write_steps(mask, false);

        if (ret < 0) {
            return ret;
        }
        cycle->high = false;
        ++cycle->pulses;
        if (input < 0) {
            return input;
        }
        return (cycle->phase == LATCH ? 100000 : 50000) - RAMP_HIGH_US;
    }
    if (input < 0) {
        return input;
    }
    if (input == !home_away(cycle->phase)) {
        /* Pause immediately, then require three matching samples. */
        if (++cycle->matches < 3) {
            return 10000;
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
    if (start->known != 7) {
        return -EACCES;
    }
    *move = (struct scope_move){.target = *start};
    for (int i = 0; i < 3; ++i) {
        if (!xyz[i].steps_per_mm || um[i] > xyz[i].travel_mm * 1000U) {
            return -ERANGE;
        }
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
