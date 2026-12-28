#ifndef BATCHFDM_PREVIEW_H
#define BATCHFDM_PREVIEW_H

#include <stdbool.h>
#include <stdint.h>
#include "step_line.h"

#define UNITS_PER_MM 100000LL

/* Zero initialization starts a new preview in absolute millimetres. */
struct preview {
    int64_t position[STEP_CHANNELS];
    int64_t filament;
    int64_t feed;
    uint64_t pulses[STEP_CHANNELS];
    uint64_t slots;
    uint32_t moves;
    int hotend;
    int bed;
    int fan;
    bool homed;
    bool relative;
    bool relative_e;
};

/* Returns NULL on success or an error string. Errors leave state unchanged. */
const char *preview_line(struct preview *state, const char *line);

#endif
