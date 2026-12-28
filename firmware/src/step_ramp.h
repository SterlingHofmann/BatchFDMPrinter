#ifndef BATCHFDM_STEP_RAMP_H
#define BATCHFDM_STEP_RAMP_H

#include <stdbool.h>
#include "step_line.h"

#define RAMP_MAX_STEPS 64
#define RAMP_MIN_RATE 20
#define RAMP_MAX_RATE 160
#define RAMP_HIGH_US 1000

struct step_ramp {
    struct step_line line;
    uint16_t period_us[RAMP_MAX_STEPS];
    uint8_t active;
    uint8_t high;
    uint16_t completed;
};

int step_ramp_init(struct step_ramp *ramp, const uint16_t pulses[STEP_CHANNELS],
                   unsigned int rate);

/* Return delay to next alarm in us, zero on completion or negative on fault.
 * Caller must force all active pins low on exit. */
int step_ramp_edge(struct step_ramp *ramp, uint8_t blocked,
                   int (*write_steps)(uint8_t mask, bool high));

#endif
