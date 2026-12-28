#include "step_line.h"

void step_line_init(struct step_line *line, const uint16_t pulses[STEP_CHANNELS])
{
    /* The busiest channel steps on every slot. Slower channels share
     * those slots in proportion to their requested pulse counts. */
    line->slots = 0;
    for (int i = 0; i < STEP_CHANNELS; ++i) {
        line->pulses[i] = pulses[i];
        if (pulses[i] > line->slots) {
            line->slots = pulses[i];
        }
    }
    line->remaining = line->slots;
    for (int i = 0; i < STEP_CHANNELS; ++i) {
        /* Center each axis within half a step of its ideal position. */
        line->error[i] = line->slots / 2;
    }
}

uint8_t step_line_next(struct step_line *line)
{
    if (line->remaining == 0) {
        return 0;
    }

    uint8_t mask = 0;
    for (int i = 0; i < STEP_CHANNELS; ++i) {
        /* Carry fractional steps forward using slots as the denominator. */
        line->error[i] += line->pulses[i];
        if (line->error[i] >= line->slots) {
            line->error[i] -= line->slots;
            mask |= 1U << i;
        }
    }
    --line->remaining;
    return mask;
}
