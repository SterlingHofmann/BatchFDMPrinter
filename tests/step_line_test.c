#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "step_line.h"

static void check_line(uint16_t x, uint16_t y, uint16_t z, uint16_t e)
{
    const uint16_t target[] = {x, y, z, e};
    unsigned int actual[STEP_CHANNELS] = {0};
    struct step_line line;
    int slots = 0;

    step_line_init(&line, target);
    for (int i = 0; i < STEP_CHANNELS; ++i) {
        if (target[i] > slots) {
            slots = target[i];
        }
    }
    assert(line.slots == slots);
    for (int tick = 1; tick <= slots; ++tick) {
        uint8_t mask = step_line_next(&line);

        assert(mask > 0 && mask < (1U << STEP_CHANNELS));
        for (int i = 0; i < STEP_CHANNELS; ++i) {
            actual[i] += (mask >> i) & 1U;
            /* Check the interpolation error without rounding or float math. */
            long long error = (long long)actual[i] * slots - (long long)tick * target[i];
            assert(2 * llabs(error) <= slots);
        }
    }
    assert(step_line_next(&line) == 0);
    assert(line.remaining == 0);
    for (int i = 0; i < STEP_CHANNELS; ++i) {
        assert(actual[i] == target[i]);
    }
}

int main(void)
{
    for (int x = 0; x <= 64; ++x) {
        for (int y = 0; y <= 64; ++y) {
            for (int z = 0; z <= 64; ++z) {
                check_line(x, y, z, 0);
            }
        }
    }
    check_line(0, 0, 0, 64);
    check_line(UINT16_MAX, 1, 32768, 65534);
    puts("Step interpolation passed for all 274625 bench XYZ combinations and E/boundary cases.");
    return 0;
}
