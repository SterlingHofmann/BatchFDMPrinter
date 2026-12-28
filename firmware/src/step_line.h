#ifndef BATCHFDM_STEP_LINE_H
#define BATCHFDM_STEP_LINE_H

#include <stdint.h>

/* Channel order is X, Y, Z, E. One mask represents one time slot. */
#define STEP_CHANNELS 4

struct step_line {
    uint16_t pulses[STEP_CHANNELS];
    uint32_t error[STEP_CHANNELS];
    uint16_t slots;
    uint16_t remaining;
};

void step_line_init(struct step_line *line, const uint16_t pulses[STEP_CHANNELS]);
uint8_t step_line_next(struct step_line *line);

#endif
