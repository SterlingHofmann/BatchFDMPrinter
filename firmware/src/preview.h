#ifndef BATCHFDM_PREVIEW_H
#define BATCHFDM_PREVIEW_H

#include <stdbool.h>
#include <stdint.h>
#include "step_line.h"

#define UNITS_PER_MM 100000LL

/* The latest G0/G1 can be replayed without retaining an entire job in RAM.
 * Each slot advances one or more axes. Bit order is X, Y, Z, E. */
struct motion_segment {
    struct step_line line;
    uint8_t negative;
    double distance_mm;
    double peak_mm_s;
    double duration_s;
};

/* Zero initialization starts a new preview in absolute millimetres. */
struct preview {
    /* Fixed-point G-code coordinates. G92 E changes position[E] only. */
    int64_t position[STEP_CHANNELS];
    int64_t filament;
    int64_t feed; /* Fixed-point mm/min, modal across moves. */
    struct motion_segment last;
    double motion_s;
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

/* Advance a copy of the segment. Return the step mask and time from the
 * segment start, or zero when there are no more slots. */
uint8_t preview_next_slot(struct motion_segment *segment, double *elapsed_s);

#endif
