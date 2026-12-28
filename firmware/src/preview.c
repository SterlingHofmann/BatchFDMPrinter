#include "preview.h"
#include "geometry.h"

#include <ctype.h>
#include <math.h>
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

/* Simulation assumption in mm/s^2. The scope ramp uses slots/s^2. */
#define PREVIEW_ACCEL_MM_S2 500.0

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
    /* Round endpoints, so repeated sub-step moves accumulate correctly. */
    int64_t scaled = position * (axis == E ? 93 : xyz[axis].steps_per_mm);
    return (scaled + (scaled < 0 ? -1 : 1) * (UNITS_PER_MM / 2)) / UNITS_PER_MM;
}

/* Model a straight line from rest to rest. The two ramps together need
 * v^2/a millimetres. Shorter paths have a triangular velocity profile. */
static void plan_segment(struct preview *next, const double delta_mm[STEP_CHANNELS])
{
    struct motion_segment *segment = &next->last;
    double squared_mm = 0;

    for (int i = X; i <= Z; ++i) {
        squared_mm += delta_mm[i] * delta_mm[i];
    }
    /* Extrusion shares the XYZ clock. Only pure E moves use filament length. */
    double distance = squared_mm > 0 ? sqrt(squared_mm) : fabs(delta_mm[E]);
    if (distance == 0) {
        return;
    }
    double feed = (double)next->feed / UNITS_PER_MM / 60.0;
    double peak = sqrt(distance * PREVIEW_ACCEL_MM_S2);

    if (feed < peak) {
        peak = feed;
    }
    segment->distance_mm = distance;
    segment->peak_mm_s = peak;
    segment->duration_s = distance / peak + peak / PREVIEW_ACCEL_MM_S2;
    next->motion_s += segment->duration_s;
}

uint8_t preview_next_slot(struct motion_segment *segment, double *elapsed_s)
{
    struct step_line *line = &segment->line;
    uint8_t mask = step_line_next(line);

    if (!mask) {
        return 0;
    }
    /* Invert distance to time on the nearer half of the symmetric path.
     * Use the slot index directly so interval rounding never accumulates. */
    unsigned int slot = line->slots - line->remaining;
    bool second_half = slot > line->remaining;
    unsigned int nearest = second_half ? line->remaining : slot;
    double distance = segment->distance_mm * nearest / line->slots;
    double peak = segment->peak_mm_s;
    double ramp_distance = peak * peak / (2 * PREVIEW_ACCEL_MM_S2);
    double time = distance <= ramp_distance
        ? sqrt(2 * distance / PREVIEW_ACCEL_MM_S2)
        : peak / PREVIEW_ACCEL_MM_S2 + (distance - ramp_distance) / peak;

    *elapsed_s = second_half ? segment->duration_s - time : time;
    return mask;
}

static const char *move(struct preview *next, const struct command *cmd)
{
    uint16_t counts[STEP_CHANNELS] = {0};
    double delta_mm[STEP_CHANNELS] = {0};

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

    next->last = (struct motion_segment){0};
    for (int i = X; i <= E; ++i) {
        if (!(cmd->present & FIELD(i))) {
            continue;
        }
        bool relative = i == E ? next->relative_e : next->relative;
        int64_t delta = cmd->value[i] - (relative ? 0 : next->position[i]);
        int64_t start = i == E ? next->filament : next->position[i];
        int64_t end = start + delta;

        if (i != E && (end < 0 || end > xyz[i].travel_mm * UNITS_PER_MM)) {
            return "outside simulated XYZ travel";
        }
        int64_t steps = step_position(i, end) - step_position(i, start);
        if (steps < -UINT16_MAX || steps > UINT16_MAX) {
            return "segment exceeds 65535 steps on one axis";
        }
        counts[i] = steps < 0 ? -steps : steps;
        if (steps < 0) {
            next->last.negative |= FIELD(i);
        }
        delta_mm[i] = (double)delta / UNITS_PER_MM;
        next->position[i] += delta;
        if (i == E) {
            next->filament = end;
        }
        next->pulses[i] += counts[i];
    }

    step_line_init(&next->last.line, counts);
    plan_segment(next, delta_mm);
    next->slots += next->last.line.slots;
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
    /* Commit atomically at line granularity. A rejected later axis must
     * leave the prior position, modal feed and cumulative time intact. */
    struct preview next = *state;
    error = apply(&next, &cmd);
    if (!error) {
        *state = next;
    }
    return error;
}
