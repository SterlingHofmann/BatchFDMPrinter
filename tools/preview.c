#include <stdio.h>
#include <stdlib.h>

#include "preview.h"

static int simulate(FILE *input)
{
    struct preview state = {0};
    unsigned long line_number = 1;
    char line[1024];
    size_t length = 0;
    int ch;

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
        const char *error = preview_line(&state, line);
        if (error) {
            fprintf(stderr, "Line %lu: %s\n%.120s\n", line_number, error, line);
            return EXIT_FAILURE;
        }
        ++line_number;
        length = 0;
    }
    if (ferror(input) || !state.moves) {
        fputs("File read failed or no motion commands found.\n", stderr);
        return EXIT_FAILURE;
    }

    printf("Simulation: %u moves, %llu coordinated slots\n", state.moves,
           (unsigned long long)state.slots);
    for (int i = 0; i < STEP_CHANNELS; ++i) {
        printf("%c final %11.5f mm, %llu pulses\n", "XYZE"[i],
               (double)state.position[i] / UNITS_PER_MM, (unsigned long long)state.pulses[i]);
    }
    printf("Net filament %.5f mm\n", (double)state.filament / UNITS_PER_MM);
    printf("Final requests: hotend %d C, bed %d C, fan %d/255\n",
           state.hotend, state.bed, state.fan);
    if (state.hotend || state.bed) {
        fputs("Preview ended with an active heater request.\n", stderr);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fputs("Usage: preview FILE.gcode\n", stderr);
        return EXIT_FAILURE;
    }
    FILE *input = fopen(argv[1], "rb");
    if (!input) {
        perror(argv[1]);
        return EXIT_FAILURE;
    }
    int result = simulate(input);
    fclose(input);
    return result;
}
