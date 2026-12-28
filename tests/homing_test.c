#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "homing.h"

static uint8_t pins;
static unsigned int rises;

static int record(uint8_t mask, bool high)
{
    assert(mask && mask <= 7);
    assert(high ? !pins : pins == mask);
    pins = high ? mask : 0;
    rises += high;
    return 0;
}

static int fail(uint8_t mask, bool high)
{
    (void)mask;
    (void)high;
    return -EIO;
}

static void check_cycle(uint8_t mask, unsigned int distance)
{
    struct home_cycle cycle = {0};
    rises = 0;
    for (int phase = 0; phase < HOME_DONE; ++phase) {
        int waiting = phase % 2;

        assert((int)cycle.phase == phase && home_away(cycle.phase) == waiting);
        for (unsigned int i = 0; i < distance; ++i) {
            /* Bounce back after two samples. No steps during confirmation. */
            assert(home_edge(&cycle, !waiting, mask, record) == 10000);
            assert(home_edge(&cycle, !waiting, mask, record) == 10000);
            assert(!pins);
            assert(home_edge(&cycle, waiting, mask, record) == 1000);
            assert(pins == mask);
            assert(home_edge(&cycle, waiting, mask, record) ==
                   (phase == LATCH ? 99000 : 49000));
        }
        assert(home_edge(&cycle, !waiting, mask, record) == 10000);
        assert(home_edge(&cycle, !waiting, mask, record) == 10000);
        assert(home_edge(&cycle, !waiting, mask, record) == 0);
        assert(!pins && !cycle.pulses && !cycle.matches);
    }
    assert(cycle.phase == HOME_DONE && rises == 4 * distance);
    assert(home_edge(&cycle, 0, mask, record) == -EINVAL);
}

static void check_faults(void)
{
    for (int phase = 0; phase < HOME_DONE; ++phase) {
        int waiting = phase % 2;
        struct home_cycle cycle = {.phase = phase};

        rises = 0;
        for (int i = 0; i < 64; ++i) {
            assert(home_edge(&cycle, waiting, 1, record) > 0);
            assert(home_edge(&cycle, waiting, 1, record) > 0);
        }
        assert(home_edge(&cycle, waiting, 1, record) == -ERANGE);
        assert(rises == 64 && !pins);

        cycle = (struct home_cycle){.phase = phase};
        assert(home_edge(&cycle, -ENODEV, 1, record) == -ENODEV);
        assert(home_edge(&cycle, waiting, 1, fail) == -EIO);
        assert(home_edge(&cycle, waiting, 1, record) > 0);
        assert(home_edge(&cycle, waiting, 1, fail) == -EIO);
        assert(home_edge(&cycle, -ENODEV, 1, record) == -ENODEV);
        assert(!pins);
    }
}

static void check_position(void)
{
    struct scope_position pos = {0};
    struct scope_move m;
    uint32_t target[] = {500, 250, 100};

    /* Try every incomplete combination of X, Y and Z origins. */
    for (pos.known = 0; pos.known < 7; ++pos.known) {
        assert(scope_plan(&pos, target, &m) == -EACCES);
    }
    assert(scope_plan(&pos, target, &m) == 0);
    assert(m.directions == 7 && !m.pulses[3]);
    assert(m.pulses[0] == 40 && m.pulses[1] == 20 && m.pulses[2] == 40);
    struct step_ramp r;
    assert(step_ramp_init(&r, m.pulses, 100) == 0);
    while (r.completed < 10) {
        assert(step_ramp_edge(&r, 0, record) > 0);
    }
    assert(step_ramp_edge(&r, 2, record) == -ECANCELED);
    assert(!pins && !pos.steps[0]);
    assert(step_ramp_init(&r, m.pulses, 100) == 0);
    int delay;
    do {
        delay = step_ramp_edge(&r, 0, record);
    } while (delay > 0);
    assert(delay == 0 && r.completed == 40);
    pos = m.target;
    assert(scope_plan(&pos, target, &m) == 0);
    assert(!m.pulses[0] && !m.pulses[1] && !m.pulses[2]);
    assert(scope_plan(&pos, (uint32_t[]){6, 500, 0}, &m) == 0);
    assert(m.directions == 2 && m.pulses[0] == 40 && m.pulses[2] == 40);
    assert(scope_plan(&pos, (uint32_t[]){7, 500, 0}, &m) == 0);
    assert(m.pulses[0] == 39);

    /* Traverse the entire volume in legal increments including full-height Z. */
    pos = (struct scope_position){.known = 7};
    uint32_t end[] = {220000, 220000, 250000};
    for (int axis = 0; axis < 3; ++axis) {
        uint32_t um[3] = {0};
        uint32_t stride = axis == 2 ? 160 : 800;

        memset(pos.steps, 0, sizeof(pos.steps));
        um[axis] = stride + 20;
        assert(scope_plan(&pos, um, &m) == -E2BIG);
        um[axis] = 0;
        while (um[axis] < end[axis]) {
            um[axis] += stride;
            if (um[axis] > end[axis]) {
                um[axis] = end[axis];
            }
            assert(scope_plan(&pos, um, &m) == 0);
            assert(m.pulses[axis] <= 64);
            pos = m.target;
        }
        assert(pos.steps[axis] == (axis == 2 ? 100000U : 17600U));
        ++um[axis];
        assert(scope_plan(&pos, um, &m) == -ERANGE);
        um[axis] = UINT32_MAX;
        assert(scope_plan(&pos, um, &m) == -ERANGE);
    }
}

int main(void)
{
    for (int axis = 0; axis < 3; ++axis) {
        for (int distance = 1; distance <= 64; ++distance) {
            check_cycle(1U << axis, distance);
        }
    }
    check_faults();
    check_position();
    puts("Passed 192 homing cycles, switch and GPIO faults, and XYZ position checks.");
}
