#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "preview.h"

/* Replay a copy so the summary remains available after the final slot.
 * CSV values are signed pulse increments, including retractions. */
static int trace_move(const struct preview *state, unsigned long line_number, double start_s)
{
    struct motion_segment segment = state->last;
    double elapsed_s;
    uint8_t mask;

    while ((mask = preview_next_slot(&segment, &elapsed_s)) != 0) {
        int step[STEP_CHANNELS] = {0};
        for (int i = 0; i < STEP_CHANNELS; ++i) {
            if (mask & (1U << i)) {
                step[i] = (segment.negative & (1U << i)) ? -1 : 1;
            }
        }
        if (printf("%lu,%u,%.9f,%d,%d,%d,%d\n", line_number, state->moves,
                   start_s + elapsed_s, step[0], step[1], step[2], step[3]) < 0) {
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}

static int simulate(FILE *input, bool trace)
{
    struct preview state = {0};
    unsigned long line_number = 1;
    char line[1024];
    size_t length = 0;
    int ch;

    /* Keep stdout machine-readable during CSV export. Stream one line at a
     * time, including a final unterminated line, and reject embedded NULs. */
    FILE *report = trace ? stderr : stdout;
    if (trace) {
        puts("line,move,time_s,x,y,z,e");
    }
    while ((ch = fgetc(input)) != EOF || length > 0) {
        if (ch == 0 || (length == sizeof(line) - 1 && ch != '\n' && ch != EOF)) {
            fprintf(stderr, "Line %lu: binary input or line over 1023 bytes\n", line_number);
            return EXIT_FAILURE;
        }
        if (ch != '\n' && ch != EOF) {
            line[length++] = (char)ch;
            continue;
        }
        line[length] = 0;
        uint32_t previous_moves = state.moves;
        double start_s = state.motion_s;
        const char *error = preview_line(&state, line);
        if (error) {
            fprintf(stderr, "Line %lu: %s\n%.120s\n", line_number, error, line);
            return EXIT_FAILURE;
        }
        if (trace && previous_moves != state.moves &&
            trace_move(&state, line_number, start_s) != EXIT_SUCCESS) {
            fputs("Could not write step trace.\n", stderr);
            return EXIT_FAILURE;
        }
        ++line_number;
        length = 0;
    }
    if (ferror(input) || !state.slots) {
        fputs("File read failed or no motion commands found.\n", stderr);
        return EXIT_FAILURE;
    }

    fprintf(report, "Simulation: %u moves, %llu coordinated slots\n", state.moves,
            (unsigned long long)state.slots);
    fprintf(report, "Estimated motion: %.6f s (full stop per move, excludes heat and homing)\n",
            state.motion_s);
    for (int i = 0; i < STEP_CHANNELS; ++i) {
        fprintf(report, "%c final %11.5f mm, %llu pulses\n", "XYZE"[i],
                (double)state.position[i] / UNITS_PER_MM, (unsigned long long)state.pulses[i]);
    }
    fprintf(report, "Net filament %.5f mm\n", (double)state.filament / UNITS_PER_MM);
    fprintf(report, "Final requests: hotend %d C, bed %d C, fan %d/255\n",
            state.hotend, state.bed, state.fan);
    if (state.hotend || state.bed) {
        fputs("Preview ended with an active heater request.\n", stderr);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    bool trace = argc == 3 && strcmp(argv[1], "--trace") == 0;
    if (!trace && argc != 2) {
        fputs("Usage: preview [--trace] FILE.gcode\n", stderr);
        return EXIT_FAILURE;
    }
    const char *path = argv[argc - 1];
    FILE *input = fopen(path, "rb");
    if (!input) {
        perror(path);
        return EXIT_FAILURE;
    }
    int result = simulate(input, trace);
    fclose(input);
    if (fflush(stdout) == EOF || ferror(stdout)) {
        return EXIT_FAILURE;
    }
    return result;
}
