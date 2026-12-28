#ifndef BATCHFDM_BENCH_INPUTS_H_
#define BATCHFDM_BENCH_INPUTS_H_

enum bench_limit {
    BENCH_LIMIT_X,
    BENCH_LIMIT_Y,
    BENCH_LIMIT_Z,
    BENCH_LIMIT_COUNT
};

enum bench_thermistor {
    BENCH_BED,
    BENCH_HOTEND,
    BENCH_THERMISTOR_COUNT
};

/* Negative results are errors. Limit inputs read 0 for closed and 1 for open. */
int bench_read_limit(enum bench_limit input);
int bench_read_adc(enum bench_thermistor input);

#endif
