#include "preview.h"

#include <ctype.h>
#include <stddef.h>
#include <string.h>

enum field { X, Y, Z, E, F, S, FIELD_COUNT };
static const char fields[] = "XYZEFS";

struct command {
    char family;
    int code;
    unsigned int present;
    int64_t value[FIELD_COUNT];
};

#define FIELD(i) (1U << (i))

static void skip_spaces(const char **cursor)
{
    while (isspace((unsigned char)**cursor)) {
        ++*cursor;
    }
}

/* Parse fixed-point decimal words directly so compact X1E2 means two words. */
static bool decimal(const char **cursor, int64_t *value)
{
    const char *p = *cursor;
    bool negative = *p == '-';
    bool digits = false;
    int64_t whole = 0;
    int64_t fraction = 0;

    if (negative || *p == '+') {
        ++p;
    }
    while (isdigit((unsigned char)*p)) {
        digits = true;
        whole = whole * 10 + (*p++ - '0');
        if (whole > 1000000) {
            return false;
        }
    }
    if (*p == '.') {
        ++p;
        int scale = UNITS_PER_MM;
        while (isdigit((unsigned char)*p)) {
            digits = true;
            scale /= 10;
            if (!scale && *p != '0') {
                return false;
            }
            fraction += (*p++ - '0') * scale;
        }
    }
    *value = whole * UNITS_PER_MM + fraction;
    if (negative) {
        *value = -*value;
    }
    *cursor = p;
    return digits;
}

static const char *parse(const char *p, struct command *cmd)
{
    skip_spaces(&p);
    if (!*p || *p == ';') {
        return NULL;
    }
    cmd->family = toupper((unsigned char)*p++);
    if ((cmd->family != 'G' && cmd->family != 'M') || !isdigit((unsigned char)*p)) {
        return "expected a G or M command";
    }
    while (isdigit((unsigned char)*p)) {
        cmd->code = cmd->code * 10 + (*p++ - '0');
        if (cmd->code > 999) {
            return "unsupported command number";
        }
    }
    skip_spaces(&p);
    while (*p && *p != ';') {
        const char *field = strchr(fields, toupper((unsigned char)*p++));
        if (!field) {
            return "unsupported word";
        }
        int index = field - fields;
        if (cmd->present & FIELD(index)) {
            return "duplicate word";
        }
        cmd->present |= FIELD(index);
        if (!decimal(&p, &cmd->value[index])) {
            return "invalid or excessive decimal value";
        }
        skip_spaces(&p);
    }
    return NULL;
}

static int64_t step_position(int axis, int64_t position)
{
    /* Provisional simulation geometry, independent of the bench driver straps. */
    static const int steps_per_mm[] = {80, 80, 400, 93};
    int64_t scaled = position * steps_per_mm[axis];
    return (scaled + (scaled < 0 ? -1 : 1) * (UNITS_PER_MM / 2)) / UNITS_PER_MM;
}

static const char *move(struct preview *next, const struct command *cmd)
{
    static const int travel_mm[] = {220, 220, 250};
    uint16_t counts[STEP_CHANNELS] = {0};

    if (!cmd->present || (cmd->present & FIELD(S))) {
        return "expected XYZEF words";
    }
    if (cmd->present & FIELD(F)) {
        next->feed = cmd->value[F];
        if (next->feed <= 0) {
            return "feed must be positive";
        }
    }
    if (cmd->present == FIELD(F)) {
        return NULL;
    }
    if (!next->homed || !next->feed) {
        return "need simulated G28 and a positive feed before motion";
    }
    if (next->moves >= 10000000) {
        return "preview move limit reached";
    }

    for (int i = X; i <= E; ++i) {
        if (!(cmd->present & FIELD(i))) {
            continue;
        }
        bool relative = i == E ? next->relative_e : next->relative;
        int64_t delta = cmd->value[i] - (relative ? 0 : next->position[i]);
        int64_t start = i == E ? next->filament : next->position[i];
        int64_t end = start + delta;

        if (i != E && (end < 0 || end > travel_mm[i] * UNITS_PER_MM)) {
            return "outside simulated XYZ travel";
        }
        int64_t steps = step_position(i, end) - step_position(i, start);
        if (steps < -UINT16_MAX || steps > UINT16_MAX) {
            return "segment exceeds 65535 steps on one axis";
        }
        counts[i] = steps < 0 ? -steps : steps;
        next->position[i] += delta;
        if (i == E) {
            next->filament = end;
        }
        next->pulses[i] += counts[i];
    }

    struct step_line line;
    step_line_init(&line, counts);
    next->slots += line.slots;
    ++next->moves;
    return NULL;
}

static const char *apply(struct preview *next, const struct command *cmd)
{
    if (cmd->family == 'G') {
        switch (cmd->code) {
        case 0:
        case 1:
            return move(next, cmd);
        case 92:
            if (cmd->present != FIELD(E)) {
                return "only G92 E is supported";
            }
            next->position[E] = cmd->value[E];
            return NULL;
        }
    }
    if (cmd->family == 'M') {
        int64_t setting = cmd->value[S];
        switch (cmd->code) {
        case 104:
        case 109:
        case 140:
        case 190:
        case 106:
            if (cmd->present != FIELD(S) || setting < 0 || setting % UNITS_PER_MM) {
                return "expected one nonnegative integer S word";
            }
            setting /= UNITS_PER_MM;
            if (cmd->code == 106) {
                if (setting > 255) {
                    return "fan setting exceeds 255";
                }
                next->fan = setting;
            } else if (cmd->code == 104 || cmd->code == 109) {
                next->hotend = setting;
            } else {
                next->bed = setting;
            }
            return NULL;
        }
    }
    if (cmd->present) {
        return "unsupported command or parameters";
    }

    if (cmd->family == 'G') {
        switch (cmd->code) {
        case 21:
            return NULL;
        case 28:
            next->homed = true;
            next->position[X] = next->position[Y] = next->position[Z] = 0;
            return NULL;
        case 90:
        case 91:
            next->relative = cmd->code == 91;
            next->relative_e = next->relative;
            return NULL;
        }
    } else {
        switch (cmd->code) {
        case 82:
        case 83:
            next->relative_e = cmd->code == 83;
            return NULL;
        case 84:
            next->homed = false;
            return NULL;
        case 105:
            return NULL;
        case 107:
            next->fan = 0;
            return NULL;
        }
    }
    return "unsupported command";
}

const char *preview_line(struct preview *state, const char *line)
{
    struct command cmd = {0};
    const char *error = parse(line, &cmd);

    if (error || !cmd.family) {
        return error;
    }
    struct preview next = *state;
    error = apply(&next, &cmd);
    if (!error) {
        *state = next;
    }
    return error;
}
