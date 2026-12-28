/* Serial bench diagnostics. Only explicit isolated jogs may assert ENN.
 * Scope positions are commanded pulses, independent of G-code preview. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/counter.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#ifdef CONFIG_HTTP_SERVER
#include <zephyr/net/http/server.h>
#endif
#include <zephyr/shell/shell.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include "bench_inputs.h"
#include "homing.h"
#include "step_ramp.h"
#include "tmc2209.h"

#define BENCH_NODE DT_PATH(zephyr_user)
#define MAX_STEPS RAMP_MAX_STEPS
#define INDEX_STEP BIT(5)
#define UART_CYCLES 10
#define UART_MULTIDROP_SENDDELAY (2U << 8)

static const struct gpio_dt_spec enable = GPIO_DT_SPEC_GET(BENCH_NODE, driver_enable_gpios);
static const struct {
    struct gpio_dt_spec step;
    struct gpio_dt_spec dir;
} axes[] = {
    {GPIO_DT_SPEC_GET(BENCH_NODE, x_step_gpios), GPIO_DT_SPEC_GET(BENCH_NODE, x_dir_gpios)},
    {GPIO_DT_SPEC_GET(BENCH_NODE, y_step_gpios), GPIO_DT_SPEC_GET(BENCH_NODE, y_dir_gpios)},
    {GPIO_DT_SPEC_GET(BENCH_NODE, z_step_gpios), GPIO_DT_SPEC_GET(BENCH_NODE, z_dir_gpios)},
    {GPIO_DT_SPEC_GET(BENCH_NODE, e_step_gpios), GPIO_DT_SPEC_GET(BENCH_NODE, e_dir_gpios)},
};
static const char axis_names[] = "XYZE";
BUILD_ASSERT(ARRAY_SIZE(axes) == STEP_CHANNELS);
static const struct gpio_dt_spec limits[] = {
    GPIO_DT_SPEC_GET(BENCH_NODE, x_limit_gpios),
    GPIO_DT_SPEC_GET(BENCH_NODE, y_limit_gpios),
    GPIO_DT_SPEC_GET(BENCH_NODE, z_limit_gpios),
};

static const struct adc_dt_spec thermistors[] = {
    ADC_DT_SPEC_GET_BY_IDX(BENCH_NODE, 0),
    ADC_DT_SPEC_GET_BY_IDX(BENCH_NODE, 1),
};
static const char *const thermistor_names[] = {"bed", "hotend"};
static const struct device *const driver_uart = DEVICE_DT_GET(DT_NODELABEL(uart1));

static bool motion_ready;
static bool jog_inhibited;
static bool axis_ready[ARRAY_SIZE(axes)];
static bool limit_ready[ARRAY_SIZE(limits)];
static bool adc_ready[ARRAY_SIZE(thermistors)];
static atomic_t inputs_ready;
K_MUTEX_DEFINE(adc_lock);

int bench_read_limit(enum bench_limit input)
{
    if ((unsigned int)input >= ARRAY_SIZE(limits)) {
        return -EINVAL;
    }
    if (!atomic_get(&inputs_ready) || !limit_ready[input]) {
        return -ENODEV;
    }
    return gpio_pin_get_dt(&limits[input]);
}

int bench_read_adc(enum bench_thermistor input)
{
    if ((unsigned int)input >= ARRAY_SIZE(thermistors)) {
        return -EINVAL;
    }
    if (!atomic_get(&inputs_ready) || !adc_ready[input]) {
        return -ENODEV;
    }

    const struct adc_dt_spec *spec = &thermistors[input];
    uint16_t sample;
    struct adc_sequence sequence = {
        .buffer = &sample,
        .buffer_size = sizeof(sample),
    };
    int ret = adc_sequence_init_dt(spec, &sequence);

    if (ret == 0) {
        k_mutex_lock(&adc_lock, K_FOREVER);
        ret = adc_read_dt(spec, &sequence);
        k_mutex_unlock(&adc_lock);
    }
    return ret < 0 ? ret : sample;
}

static int cmd_limits(const struct shell *sh, size_t argc, char **argv)
{
    int result = 0;

    for (size_t i = 0; i < ARRAY_SIZE(limits); ++i) {
        int state = bench_read_limit(i);

        if (state < 0) {
            shell_error(sh, "%c input error (%d)", "XYZ"[i], state);
            result = state;
        } else {
            shell_print(sh, "%c %s", "XYZ"[i], state ? "OPEN / TRIPPED" : "CLOSED");
        }
    }

    return result;
}

static int cmd_adc(const struct shell *sh, size_t argc, char **argv)
{
    int result = 0;

    for (size_t i = 0; i < ARRAY_SIZE(thermistors); ++i) {
        int ret = bench_read_adc(i);
        if (ret < 0) {
            shell_error(sh, "%s ADC error (%d)", thermistor_names[i], ret);
            result = ret;
        } else {
            shell_print(sh, "%s raw=%d", thermistor_names[i], ret);
        }
    }

    return result;
}

static int cmd_sd(const struct shell *sh, size_t argc, char **argv)
{
    static uint8_t sector[512];
    uint32_t sector_count, sector_size;
    int ret = disk_access_init("SD");

    if (ret < 0) {
        shell_error(sh, "SD initialization failed (%d)", ret);
        return ret;
    }

    ret = disk_access_ioctl("SD", DISK_IOCTL_GET_SECTOR_COUNT, &sector_count);
    if (ret == 0) {
        ret = disk_access_ioctl("SD", DISK_IOCTL_GET_SECTOR_SIZE, &sector_size);
    }
    if (ret == 0) {
        ret = sector_size == sizeof(sector) ? disk_access_read("SD", sector, 0, 1) : -EIO;
    }
    int deinit = disk_access_ioctl("SD", DISK_IOCTL_CTRL_DEINIT, NULL);

    if (ret < 0 || deinit < 0) {
        shell_error(sh, "SD test failed (read %d, deinit %d)", ret, deinit);
        return ret < 0 ? ret : deinit;
    }
    shell_print(sh, "Read sector 0. Card has %u sectors of %u bytes.", sector_count, sector_size);
    return 0;
}

/* An echoed UART frame alone cannot prove the driver accepted the write.
 * Check the wrapping 8-bit counter and the register contents together. */
static int write_and_verify(uint8_t address, uint32_t value)
{
    uint32_t before, after, readback;
    int ret = tmc2209_read(driver_uart, address, TMC2209_IFCNT, &before);

    if (ret == 0) {
        ret = tmc2209_write(driver_uart, address, TMC2209_GCONF, value);
    }
    if (ret == 0) {
        ret = tmc2209_read(driver_uart, address, TMC2209_IFCNT, &after);
    }
    if (ret == 0) {
        ret = tmc2209_read(driver_uart, address, TMC2209_GCONF, &readback);
    }
    if (ret == 0 && ((uint8_t)(after - before) != 1 || readback != value)) {
        ret = -EIO;
    }

    return ret;
}

static int cmd_uart(const struct shell *sh, size_t argc, char **argv)
{
    uint32_t ioin, original, ifcnt;
    bool verify = argc == 3 && strcmp(argv[2], "verify") == 0;
    bool prepare = argc == 3 && strcmp(argv[2], "prepare") == 0;

    if (strlen(argv[1]) != 1 || argv[1][0] < '0' || argv[1][0] > '3' ||
        (argc == 3 && !verify && !prepare)) {
        shell_error(sh, "Usage: bench uart <0-3> [prepare|verify]");
        return -EINVAL;
    }
    if (!motion_ready || !device_is_ready(driver_uart) ||
        gpio_pin_set_dt(&enable, 0) < 0) {
        shell_error(sh, "UART or driver-disable output unavailable");
        return -EIO;
    }

    uint8_t address = argv[1][0] - '0';

    if (prepare) {
        /* Initialize all nodes before attempting reads on the shared bus. */
        int ret = tmc2209_write(driver_uart, address, TMC2209_NODECONF,
                                UART_MULTIDROP_SENDDELAY);

        if (ret < 0) {
            shell_error(sh, "Address %u setup transmission failed (%d)", address, ret);
        } else {
            shell_print(sh, "Address %u SENDDELAY setup sent. Check IFCNT after setup.", address);
        }
        return ret;
    }

    int ret = tmc2209_read(driver_uart, address, TMC2209_IOIN, &ioin);

    if (ret == 0 && ((ioin >> 24) != TMC2209_VERSION || (ioin & BIT(0)) == 0 ||
                     ((ioin >> 2) & 3U) != address)) {
        shell_error(sh, "Check chip version, ENN and address straps (IOIN=0x%08x)", ioin);
        return -EIO;
    }
    if (ret == 0) {
        ret = tmc2209_read(driver_uart, address, TMC2209_GCONF, &original);
    }
    if (ret == 0) {
        ret = tmc2209_read(driver_uart, address, TMC2209_IFCNT, &ifcnt);
    }
    if (ret < 0) {
        shell_error(sh, "Address %u UART read failed (%d)", address, ret);
        return ret;
    }

    shell_print(sh, "Address %u IOIN=0x%08x GCONF=0x%08x IFCNT=%u",
                address, ioin, original, (unsigned int)(uint8_t)ifcnt);
    if (!verify) {
        return 0;
    }

    for (int cycle = 1; cycle <= UART_CYCLES; ++cycle) {
        int changed = write_and_verify(address, original ^ INDEX_STEP);
        /* Always attempt restoration, even if the first readback failed. */
        int restored = write_and_verify(address, original);

        if (restored < 0) {
            jog_inhibited = true;
            (void)tmc2209_write(driver_uart, address, TMC2209_GCONF, original);
            shell_error(sh, "Restore unverified. Power-cycle driver and controller before jogging.");
        }
        if (changed < 0 || restored < 0) {
            shell_error(sh, "Cycle %d failed (change %d, restore %d)", cycle, changed, restored);
            return changed < 0 ? changed : restored;
        }
    }

    shell_print(sh, "%d write/read/restore cycles passed", UART_CYCLES);
    return 0;
}

static int set_steps(uint8_t mask, bool high)
{
    int result = 0;

    for (size_t i = 0; i < ARRAY_SIZE(axes); ++i) {
        if (mask & BIT(i)) {
            int ret = gpio_pin_set_dt(&axes[i].step, high);

            if (ret < 0) {
                result = ret;
                if (high) {
                    break;
                }
                /* During cleanup, still lower every other active pin. */
            }
        }
    }
    return result;
}

/* The serial shell owns timer0. On the single-core target irq_lock also
 * serializes timeout cleanup with the alarm callback. */
BUILD_ASSERT(!IS_ENABLED(CONFIG_SMP));
static const struct device *const timer = DEVICE_DT_GET(DT_CHILD(DT_NODELABEL(timer0), counter));
static K_SEM_DEFINE(trace_done, 0, 1);
static struct step_ramp ramp;
static struct scope_position position;
static struct home_cycle home;
static int home_axis;
static int (*next_edge)(void);
static int trace_result;
static bool running;

static uint8_t blocked_axes(uint8_t active)
{
    uint8_t blocked = 0;

    for (size_t i = 0; i < ARRAY_SIZE(limits); ++i) {
        if ((active & BIT(i)) && bench_read_limit(i) != 0) {
            blocked |= BIT(i);
        }
    }
    return blocked;
}

static int ramp_edge(void)
{
    return step_ramp_edge(&ramp, blocked_axes(ramp.active), set_steps);
}

static int switch_edge(void)
{
    return home_edge(&home, bench_read_limit(home_axis), BIT(home_axis), set_steps);
}

static void trace_alarm(const struct device *dev, uint8_t channel, uint32_t ticks, void *data);

static int arm_edge(uint32_t delay_us)
{
    struct counter_alarm_cfg alarm = {
        .callback = trace_alarm,
        .ticks = counter_us_to_ticks(timer, delay_us),
    };

    return counter_set_channel_alarm(timer, 0, &alarm);
}

static void trace_alarm(const struct device *dev, uint8_t channel, uint32_t ticks, void *data)
{
    /* Interrupt context. Positive results schedule the next edge in us.
     * Completion and faults wake the shell thread for cleanup and logging. */
    if (!running) {
        return;
    }
    int ret = next_edge();

    if (ret > 0) {
        ret = arm_edge(ret);
        if (ret == 0) {
            return;
        }
    }
    running = false;
    trace_result = ret;
    k_sem_give(&trace_done);
}

static int run_trace(int (*edge)(void), k_timeout_t timeout)
{
    if (!device_is_ready(timer) || !counter_get_frequency(timer)) {
        return -ENODEV;
    }
    next_edge = edge;
    k_sem_reset(&trace_done);
    int ret = counter_start(timer);

    if (ret < 0) {
        return ret;
    }
    running = true;
    ret = arm_edge(5000);
    if (ret == 0) {
        ret = k_sem_take(&trace_done, timeout) ? -ETIMEDOUT : trace_result;
    }
    /* Prevent a late callback from rearming the timer during teardown. */
    unsigned int key = irq_lock();

    running = false;
    int cancel = counter_cancel_channel_alarm(timer, 0);
    int stop = counter_stop(timer);

    irq_unlock(key);
    return ret < 0 ? ret : (cancel < 0 ? cancel : stop);
}

static int finish_trace(const struct shell *sh, uint8_t active, int ret, unsigned int completed)
{
    int disable_ret = gpio_pin_set_dt(&enable, 0);
    int step_ret = set_steps(active, false);

    if (disable_ret < 0 || step_ret < 0) {
        jog_inhibited = true;
        position.known = 0;
        shell_error(sh, "Output state unknown. Disconnect motor power and inspect wiring.");
    }
    if (ret < 0 || disable_ret < 0 || step_ret < 0) {
        shell_error(sh, "Stopped after %u slots (test %d, disable %d, step idle %d)",
                    completed, ret, disable_ret, step_ret);
        return ret < 0 ? ret : -EIO;
    }
    return 0;
}

static int run_line(const struct shell *sh, const uint16_t pulses[STEP_CHANNELS],
                    uint8_t directions, bool jog, unsigned int rate)
{
    struct step_line line;
    uint8_t active = 0;

    step_line_init(&line, pulses);
    if (line.slots == 0 || line.slots > MAX_STEPS) {
        shell_error(sh, "Use a nonzero move with at most %d pulses per axis.", MAX_STEPS);
        return -EINVAL;
    }
    for (size_t i = 0; i < ARRAY_SIZE(axes); ++i) {
        if (pulses[i] == 0) {
            continue;
        }
        if (!motion_ready || !axis_ready[i]) {
            shell_error(sh, "STEP/DIR/ENN unavailable for %c", axis_names[i]);
            return -ENODEV;
        }
        active |= BIT(i);
    }

    /* Motor power is permitted only for an isolated single-channel jog. */
    if (jog && (jog_inhibited || (active & (active - 1U)) != 0)) {
        shell_error(sh, "Jog locked. Check wiring and power-cycle driver and controller.");
        return -EACCES;
    }

    int axis = find_lsb_set(active) - 1;
    bool check_limit = jog && axis < ARRAY_SIZE(limits);

    /* Untracked pulses or a partial trace invalidate the affected origins. */
    position.known &= ~active;
    if (rate && (jog || step_ramp_init(&ramp, pulses, rate) < 0)) {
        return -EINVAL;
    }
    if (rate && blocked_axes(active)) {
        shell_error(sh, "Ramp requires closed switches on all moving axes. Check bench limits.");
        return -EACCES;
    }
    if (check_limit && bench_read_limit(axis) != 0) {
        shell_error(sh, "Jog requires a verified closed %c limit switch", axis_names[axis]);
        return -EACCES;
    }

    int ret = gpio_pin_set_dt(&enable, 0);
    if (ret == 0) {
        ret = set_steps(active, false);
    }
    for (size_t i = 0; ret == 0 && i < ARRAY_SIZE(axes); ++i) {
        if (active & BIT(i)) {
            ret = gpio_pin_set_dt(&axes[i].dir, (directions & BIT(i)) != 0);
        }
    }
    if (ret == 0 && jog) {
        ret = gpio_pin_set_dt(&enable, 1);
    }
    k_sleep(K_MSEC(5));

    unsigned int completed = 0;
    if (ret == 0 && rate) {
        ret = run_trace(ramp_edge, K_SECONDS(4));
        completed = ramp.completed;
    }
    /* Fixed-delay scope tests and isolated jogs bypass the ramp timer. */
    while (!rate && ret == 0 && line.remaining > 0) {
        if (check_limit && bench_read_limit(axis) != 0) {
            ret = -ECANCELED;
            break;
        }

        uint8_t mask = step_line_next(&line);

        ret = set_steps(mask, true);
        if (ret < 0) {
            break;
        }
        k_sleep(K_MSEC(5));
        ret = set_steps(mask, false);
        if (ret == 0) {
            ++completed;
            k_sleep(K_MSEC(5));
        }
    }

    ret = finish_trace(sh, active, ret, completed);
    if (ret < 0) {
        return ret;
    }

    if (active == BIT(axis)) {
        shell_print(sh, "%u %c pulses sent, ENN inactive", completed, axis_names[axis]);
    } else {
        shell_print(sh, "%u slots, X=%u Y=%u Z=%u, ENN inactive",
                    completed, pulses[0], pulses[1], pulses[2]);
    }
    return 0;
}

static int parse_count(const char *digits, uint16_t maximum, uint16_t *count)
{
    if (*digits == 0 || strspn(digits, "0123456789") != strlen(digits)) {
        return -EINVAL;
    }
    long value = strtol(digits, NULL, 10);
    if (value > maximum) {
        return -EINVAL;
    }
    *count = value;
    return 0;
}

static int cmd_line(const struct shell *sh, size_t argc, char **argv)
{
    uint16_t pulses[STEP_CHANNELS] = {0};
    uint8_t directions = 0;
    uint16_t rate = 0;

    if (argc == 5 && (parse_count(argv[4], RAMP_MAX_RATE, &rate) < 0 ||
                      rate < RAMP_MIN_RATE)) {
        shell_error(sh, "Expected a peak rate of 20 to 160 slots/s.");
        return -EINVAL;
    }

    for (size_t i = 0; i < 3; ++i) {
        const char *value = argv[i + 1];
        bool negative = value[0] == '-';

        if (parse_count(negative ? value + 1 : value, MAX_STEPS, &pulses[i]) < 0) {
            shell_error(sh, "Expected three signed step counts from -64 to 64.");
            return -EINVAL;
        }
        if (!negative) {
            directions |= BIT(i);
        }
    }
    return run_line(sh, pulses, directions, false, rate);
}

static int run_pulses(const struct shell *sh, size_t axis, bool jog,
                      const char *direction, const char *steps)
{
    uint16_t pulses[STEP_CHANNELS] = {0};
    bool high = strcmp(direction, "high") == 0;

    if ((!high && strcmp(direction, "low") != 0) ||
        parse_count(steps, MAX_STEPS, &pulses[axis]) < 0) {
        shell_error(sh, "Use low/high and 1-%d steps.", MAX_STEPS);
        return -EINVAL;
    }
    return run_line(sh, pulses, high ? BIT(axis) : 0, jog, 0);
}

static int cmd_x_pulses(const struct shell *sh, size_t argc, char **argv)
{
    bool jog = argc == 4;

    if (jog && strcmp(argv[3], "X_ONLY") != 0) {
        shell_error(sh, "Jog requires X_ONLY.");
        return -EINVAL;
    }
    return run_pulses(sh, 0, jog, argv[1], argv[2]);
}

static int cmd_axis(const struct shell *sh, size_t argc, char **argv)
{
    const char *axis = strlen(argv[1]) == 1 ? strchr(axis_names, argv[1][0]) : NULL;
    bool jog = argc == 5;

    if (axis == NULL || (jog && strcmp(argv[4], "ONE_DRIVER") != 0)) {
        shell_error(sh, "Use X/Y/Z/E. A motor jog requires ONE_DRIVER.");
        return -EINVAL;
    }
    return run_pulses(sh, axis - axis_names, jog, argv[2], argv[3]);
}

static int cmd_home(const struct shell *sh, size_t argc, char **argv)
{
    static const char *const prompts[] = {
        "Seek: press and hold", "Backoff: release",
        "Slow latch: press and hold", "Final release: release"
    };
    const char *axis = strlen(argv[1]) == 1 ? strchr(axis_names, argv[1][0]) : NULL;

    if (!axis || axis - axis_names >= ARRAY_SIZE(limits)) {
        shell_error(sh, "Choose X, Y or Z.");
        return -EINVAL;
    }
    home_axis = axis - axis_names;
    uint8_t mask = BIT(home_axis);

    position.known &= ~mask;
    if (!motion_ready || !axis_ready[home_axis] || bench_read_limit(home_axis) != 0) {
        shell_error(sh, "Check STEP/DIR/ENN and start with the NC switch closed.");
        return -EACCES;
    }
    home = (struct home_cycle){0};
    int ret = gpio_pin_set_dt(&enable, 0);

    if (ret == 0) {
        ret = set_steps(mask, false);
    }
    while (ret == 0 && home.phase < HOME_DONE) {
        ret = gpio_pin_set_dt(&axes[home_axis].dir, home_away(home.phase));
        if (ret == 0) {
            shell_print(sh, "Scope %c: %s", *axis, prompts[home.phase]);
            ret = run_trace(switch_edge, K_SECONDS(8));
        }
    }
    ret = finish_trace(sh, mask, ret, home.pulses);
    if (ret < 0) {
        shell_error(sh, "Home failed. Check switch state and retry from closed.");
        return ret;
    }
    position.steps[home_axis] = 0;
    position.known |= mask;
    shell_print(sh, "Scope %c zero at final release. ENN inactive.", *axis);
    return 0;
}

static int cmd_position(const struct shell *sh, size_t argc, char **argv)
{
    shell_print(sh, "Scope only, absolute steps from final release:");
    for (int i = 0; i < 3; ++i) {
        if (position.known & BIT(i)) {
            shell_print(sh, "%c %u", axis_names[i], position.steps[i]);
        } else {
            shell_print(sh, "%c unknown", axis_names[i]);
        }
    }
    return 0;
}

static int cmd_goto(const struct shell *sh, size_t argc, char **argv)
{
    uint32_t um[3];
    struct scope_move move;

    for (int i = 0; i < 3; ++i) {
        const char *arg = argv[i + 1];

        if (!*arg || strspn(arg, "0123456789") != strlen(arg) || strlen(arg) > 8) {
            shell_error(sh, "Use three nonnegative integer micrometre coordinates.");
            return -EINVAL;
        }
        um[i] = strtoul(arg, NULL, 10);
    }
    int ret = scope_plan(&position, um, &move);

    if (ret < 0) {
        shell_error(sh, "Need XYZ home, in-range targets and at most 64 steps per axis.");
        return ret;
    }
    uint8_t blocked = blocked_axes(position.known);
    if (blocked) {
        position.known &= ~blocked;
        shell_error(sh, "Check bench limits and re-home affected axes.");
        return -EACCES;
    }
    if (move.pulses[0] || move.pulses[1] || move.pulses[2]) {
        ret = run_line(sh, move.pulses, move.directions, false, 100);
        if (ret < 0) {
            return ret;
        }
        /* run_line invalidates active axes up front. Only a successful
         * trace and cleanup can restore the planned endpoint. */
        position = move.target;
    }
    return cmd_position(sh, argc, argv);
}

SHELL_STATIC_SUBCMD_SET_CREATE(bench_commands,
    SHELL_CMD_ARG(home, NULL, "<X|Y|Z> - manual switch trace, ENN inactive.", cmd_home, 2, 0),
    SHELL_CMD_ARG(position, NULL, "Scope coordinates in steps.", cmd_position, 1, 0),
    SHELL_CMD_ARG(goto, NULL, "<X um> <Y um> <Z um> - absolute scope trace.", cmd_goto, 4, 0),
    SHELL_CMD_ARG(limits, NULL, "Read NC endstop wiring.", cmd_limits, 1, 0),
    SHELL_CMD_ARG(adc, NULL, "Read raw thermistor ADC counts.", cmd_adc, 1, 0),
    SHELL_CMD_ARG(sd, NULL, "Initialize SPI microSD and read one sector.", cmd_sd, 1, 0),
    SHELL_CMD_ARG(line, NULL, "<X steps> <Y steps> <Z steps> - scope only, ENN inactive.",
                  cmd_line, 4, 0),
    SHELL_CMD_ARG(ramp, NULL, "<X> <Y> <Z> <20-160 slots/s> - scope only, NC limits.",
                  cmd_line, 5, 0),
    SHELL_CMD_ARG(axis, NULL, "<X|Y|Z|E> <low|high> <1-64> [ONE_DRIVER] - scope or jog.",
                  cmd_axis, 4, 1),
    SHELL_CMD_ARG(uart, NULL, "<0-3> [prepare|verify] - TMC2209 UART check.",
                  cmd_uart, 2, 1),
    SHELL_CMD_ARG(pulse, NULL, "<low|high> <1-64> - scope test with ENN inactive.",
                  cmd_x_pulses, 3, 0),
    SHELL_CMD_ARG(jog, NULL, "<low|high> <1-64> X_ONLY - single wired driver.",
                  cmd_x_pulses, 4, 0),
    SHELL_SUBCMD_SET_END
);
SHELL_CMD_REGISTER(bench, &bench_commands, "BatchFDM Phase 2 bench tests", NULL);

int main(void)
{
    motion_ready = gpio_is_ready_dt(&enable) &&
                   gpio_pin_configure_dt(&enable, GPIO_OUTPUT_INACTIVE) == 0;

    for (size_t i = 0; i < ARRAY_SIZE(axes); ++i) {
        axis_ready[i] = gpio_is_ready_dt(&axes[i].step) &&
                        gpio_pin_configure_dt(&axes[i].step, GPIO_OUTPUT_INACTIVE) == 0 &&
                        gpio_is_ready_dt(&axes[i].dir) &&
                        gpio_pin_configure_dt(&axes[i].dir, GPIO_OUTPUT_INACTIVE) == 0;
    }

    for (size_t i = 0; i < ARRAY_SIZE(limits); ++i) {
        limit_ready[i] = gpio_is_ready_dt(&limits[i]) &&
                         gpio_pin_configure_dt(&limits[i], GPIO_INPUT) == 0;
    }
    for (size_t i = 0; i < ARRAY_SIZE(thermistors); ++i) {
        adc_ready[i] = adc_is_ready_dt(&thermistors[i]) &&
                       adc_channel_setup_dt(&thermistors[i]) == 0;
    }

    /* Publish setup results together. Readers still check each channel. */
    atomic_set(&inputs_ready, 1);
#ifdef CONFIG_HTTP_SERVER
    int ret = http_server_start();

    if (ret < 0) {
        printk("Bench HTTP server start failed (%d)\n", ret);
    }
#endif
    printk("BatchFDM bench ready. Use 'bench --help'.\n");
    return 0;
}
