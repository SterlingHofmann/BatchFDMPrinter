#ifndef BATCHFDM_HOMING_H
#define BATCHFDM_HOMING_H

#include "step_ramp.h"

enum home_phase { SEEK, BACKOFF, LATCH, RELEASE, HOME_DONE };

struct home_cycle {
    enum home_phase phase;
    uint8_t pulses;
    uint8_t matches;
    bool high;
};

bool home_away(enum home_phase phase);

/* Start zero-initialized with the NC switch closed. Call once per alarm.
 * Positive = delay in us, zero = phase complete, negative = abort cycle.
 * Caller sets DIR between phases and enforces a wall-clock deadline. */
int home_edge(struct home_cycle *cycle, int input, uint8_t mask,
              int (*write_steps)(uint8_t mask, bool high));

struct scope_position {
    uint32_t steps[3];
    uint8_t known; /* Bits 0..2 indicate valid X, Y and Z origins. */
};

struct scope_move {
    struct scope_position target;
    uint16_t pulses[STEP_CHANNELS];
    uint8_t directions;
};

/* Commit target only after the entire trace and GPIO cleanup succeed. */
int scope_plan(const struct scope_position *start, const uint32_t um[3],
               struct scope_move *move);

#endif
