#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/drivers/adc.h>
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
#include "tmc2209.h"

#define BENCH_NODE DT_PATH(zephyr_user)
#define MAX_STEPS 64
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

static int run_pulses(const struct shell *sh, size_t axis, bool jog,
                      const char *direction, const char *steps)
{
    char *end;
    long count = strtol(steps, &end, 10);
    bool high = strcmp(direction, "high") == 0;
    bool check_limit = jog && axis < ARRAY_SIZE(limits);
    const struct gpio_dt_spec *step = &axes[axis].step;
    const struct gpio_dt_spec *dir = &axes[axis].dir;

    if ((!high && strcmp(direction, "low") != 0) ||
        strspn(steps, "0123456789") != strlen(steps) ||
        *end != '\0' || count < 1 || count > MAX_STEPS) {
        shell_error(sh, "Use low/high and 1-%d steps.", MAX_STEPS);
        return -EINVAL;
    }

    if (!motion_ready || !axis_ready[axis]) {
        shell_error(sh, "STEP/DIR/ENN unavailable");
        return -ENODEV;
    }
    if (jog && jog_inhibited) {
        shell_error(sh, "Jog locked. Check wiring and power-cycle driver and controller.");
        return -EACCES;
    }
    if (check_limit && bench_read_limit(axis) != 0) {
        shell_error(sh, "Jog requires a verified closed %c limit switch", axis_names[axis]);
        return -EACCES;
    }

    int ret = gpio_pin_set_dt(&enable, 0);
    if (ret == 0) {
        ret = gpio_pin_set_dt(step, 0);
    }
    if (ret == 0) {
        ret = gpio_pin_set_dt(dir, high);
    }
    if (ret == 0 && jog) {
        ret = gpio_pin_set_dt(&enable, 1);
    }
    k_sleep(K_MSEC(5));

    int completed = 0;

    while (ret == 0 && completed < count) {
        if (check_limit && bench_read_limit(axis) != 0) {
            ret = -ECANCELED;
            break;
        }

        ret = gpio_pin_set_dt(step, 1);
        if (ret < 0) {
            break;
        }
        k_sleep(K_MSEC(5));
        ret = gpio_pin_set_dt(step, 0);
        ++completed;
        k_sleep(K_MSEC(5));
    }

    int disable_ret = gpio_pin_set_dt(&enable, 0);
    int step_ret = gpio_pin_set_dt(step, 0);

    if (disable_ret < 0 || step_ret < 0) {
        jog_inhibited = true;
        shell_error(sh, "Output state unknown. Disconnect motor power and inspect wiring.");
    }
    if (ret < 0 || disable_ret < 0 || step_ret < 0) {
        shell_error(sh, "Stopped after %d pulses (test %d, disable %d, step idle %d)",
                    completed, ret, disable_ret, step_ret);
        return -EIO;
    }

    shell_print(sh, "%d %c pulses sent, ENN inactive", completed, axis_names[axis]);
    return 0;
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

SHELL_STATIC_SUBCMD_SET_CREATE(bench_commands,
    SHELL_CMD_ARG(limits, NULL, "Read NC endstop wiring.", cmd_limits, 1, 0),
    SHELL_CMD_ARG(adc, NULL, "Read raw thermistor ADC counts.", cmd_adc, 1, 0),
    SHELL_CMD_ARG(sd, NULL, "Initialize SPI microSD and read one sector.", cmd_sd, 1, 0),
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
