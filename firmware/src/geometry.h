#ifndef BATCHFDM_GEOMETRY_H
#define BATCHFDM_GEOMETRY_H

#include <stdint.h>

/* Provisional, compile-time settings shared by preview and scope tests. */
struct axis_geometry {
    uint16_t steps_per_mm;
    uint16_t travel_mm;
};

static const struct axis_geometry xyz[3] = {
    {80, 220}, {80, 220}, {400, 250}
};

#endif
