#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "preview.h"

static struct preview state;

static void accept(const char *line)
{
    const char *error = preview_line(&state, line);
    if (error) {
        fprintf(stderr, "%s: %s\n", line, error);
    }
    assert(!error);
}

static void reject(const char *line)
{
    unsigned char before[sizeof(state)];
    memcpy(before, &state, sizeof(state));
    assert(preview_line(&state, line));
    assert(memcmp(before, &state, sizeof(state)) == 0);
}

/* The 3-4-5 diagonal takes 0.5 s at 10 mm/s plus 0.02 s for ramps.
 * The simultaneous E motion must not lengthen the path. */
static void check_timing(void)
{
    accept("G28");
    accept("G1 X3 Y4 E2 F600");
    assert(fabs(state.motion_s - 0.52) < 1e-10);
    assert(state.last.peak_mm_s == 10);
    struct motion_segment segment = state.last;
    double time = 0;
    double previous = 0;
    unsigned int slots = 0;

    while (preview_next_slot(&segment, &time)) {
        ++slots;
        assert(time > previous);
        if (slots == 1) {
            assert(fabs(time - sqrt(2.0 * 5 / 320 / 500)) < 1e-10);
        }
        if (slots == 160) {
            assert(fabs(time - 0.26) < 1e-10);
        }
        previous = time;
    }
    assert(slots == 320 && time == state.motion_s);
    accept("G92 E0");
    accept("G1 E-1");
    assert(fabs(state.motion_s - 0.64) < 1e-10);
    assert(state.last.negative == 8);

    /* A short move cannot reach 100 mm/s. It peaks at 5 mm/s. */
    accept("G1 X3.05 F6000");
    assert(fabs(state.last.peak_mm_s - 5) < 1e-10);
    assert(fabs(state.last.duration_s - 0.02) < 1e-10);
    segment = state.last;
    double times[5] = {0};
    for (int i = 1; i <= 4; ++i) {
        assert(preview_next_slot(&segment, &times[i]) == 1);
    }
    assert(fabs(times[1] + times[3] - times[4]) < 1e-10);
    assert(times[2] - times[1] < times[1]);
    accept("G1 X3.05");
    assert(!state.last.duration_s && !state.last.line.slots);
    accept("G1 F60");
    reject("G1 X4 Y999 F600");
    assert(fabs(state.motion_s - 0.66) < 1e-10);
    accept("G1 X3.051");
    assert(!state.last.line.slots && state.motion_s > 0.66);
    accept("G1 Z163.8375 F0.00001");
    assert(state.last.line.slots == UINT16_MAX && isfinite(state.motion_s));
}

int main(void)
{
    check_timing();
    state = (struct preview){0};
    accept("; Cura comment");
    accept("  \r\n");
    reject("G0 X1 F60");
    accept("G21");
    accept("G28");
    reject("G0 X1");
    accept("G1 F1200");
    accept("g01x10y5z.2e1 ; compact\r\n");
    assert(state.moves == 1 && state.slots == 800);
    assert(state.pulses[0] == 800 && state.pulses[1] == 400);
    assert(state.pulses[2] == 80 && state.pulses[3] == 93);
    accept("G92 E0");
    accept("M83");
    accept("G1 E-.5");
    accept("G91");
    accept("G0 X-1 Y+2");
    assert(state.position[0] == 900000 && state.position[1] == 700000);
    accept("M82");
    accept("G1 E0");
    assert(state.filament == UNITS_PER_MM);
    accept("G90");
    accept("G1 X220 Y220");
    reject("G1 X1 Y220.00001 F999");
    reject("G1 Z-0.001");
    reject("G1 Z250");
    reject("G1 X1 X2");
    reject("G1 X.");
    reject("G1 X0.000001");
    reject("G1 X99999999999999999");
    reject("G1 F0");
    reject("G1 X2*42");
    reject("G1 X2 M104 S200");
    reject("G92 X0");
    reject("G28 Z");
    reject("G2 X1");
    reject("M112");
    reject("M106 S256");
    reject("M104 S-1");
    accept("M109 S200");
    accept("M190 S60");
    accept("M106 S127");
    assert(state.hotend == 200 && state.bed == 60 && state.fan == 127);
    accept("M104 S0");
    accept("M140 S0");
    accept("M107");
    assert(!state.hotend && !state.bed && !state.fan);
    accept("M84");
    reject("G1 X10");

    state = (struct preview){0};
    accept("G28");
    accept("G91");
    /* Repeated coordinate resets cannot erase accumulated filament steps. */
    for (int i = 0; i < 1000; ++i) {
        accept("G1 X0.001 E0.001 F60");
        accept("G92 E0");
    }
    assert(state.pulses[0] == 80 && state.pulses[3] == 93);
    assert(state.position[3] == 0 && state.filament == UNITS_PER_MM);
    puts("Preview tests passed.");
    return 0;
}
