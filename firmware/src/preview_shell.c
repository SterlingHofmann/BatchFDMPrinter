#include <errno.h>
#include <string.h>
#include <zephyr/shell/shell.h>

#include "preview.h"

static int cmd_preview(const struct shell *sh, size_t argc, char **argv)
{
    /* Retain a virtual job between shell commands, isolated from bench GPIO. */
    static struct preview state;

    if (strcmp(argv[1], "reset") == 0) {
        state = (struct preview){0};
    } else if (strcmp(argv[1], "status") != 0) {
        const char *error = preview_line(&state, argv[1]);
        if (error) {
            shell_error(sh, "Preview rejected: %s", error);
            return -EINVAL;
        }
    }

    shell_print(sh, "Simulation: moves=%u slots=%llu homed=%d", state.moves,
                (unsigned long long)state.slots, state.homed);
    shell_print(sh, "Estimated motion ms: %llu (last move %llu)",
                (unsigned long long)(state.motion_s * 1000 + 0.5),
                (unsigned long long)(state.last.duration_s * 1000 + 0.5));
    shell_print(sh, "XYZ micrometres: %d %d %d. Net filament micrometres: %lld",
                (int)(state.position[0] / 100), (int)(state.position[1] / 100),
                (int)(state.position[2] / 100), (long long)(state.filament / 100));
    shell_print(sh, "Requested hotend=%d bed=%d fan=%d", state.hotend, state.bed, state.fan);
    return 0;
}

SHELL_CMD_ARG_REGISTER(preview, NULL, "Simulation only: reset | status | \"G1 X10 F600\"",
                       cmd_preview, 2, 0);
