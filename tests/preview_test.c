#include <assert.h>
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

int main(void)
{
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
    for (int i = 0; i < 1000; ++i) {
        accept("G1 X0.001 E0.001 F60");
        accept("G92 E0");
    }
    assert(state.pulses[0] == 80 && state.pulses[3] == 93);
    assert(state.position[3] == 0 && state.filament == UNITS_PER_MM);
    puts("Preview tests passed.");
    return 0;
}
