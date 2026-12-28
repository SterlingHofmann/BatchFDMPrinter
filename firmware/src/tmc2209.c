#include "tmc2209.h"

#include <errno.h>
#include <string.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>

#define SYNC_BYTE 0x05
#define REPLY_ADDRESS 0xff
#define TMC2209_WRITE_FLAG 0x80
#define TIMEOUT_MS 30

/* Consume each UART byte least-significant bit first. The CRC register
 * itself shifts left, so feedback comes from its most-significant bit. */
static uint8_t crc8(const uint8_t *bytes, size_t count)
{
    uint8_t crc = 0;

    for (size_t i = 0; i < count; ++i) {
        uint8_t data = bytes[i];

        for (int bit = 0; bit < 8; ++bit) {
            bool feedback = ((crc >> 7) ^ data) & 1U;

            crc <<= 1;
            if (feedback) {
                crc ^= 0x07;
            }
            data >>= 1;
        }
    }

    return crc;
}

static int receive(const struct device *uart, uint8_t *bytes, size_t count)
{
    int64_t deadline = k_uptime_get() + TIMEOUT_MS;

    for (size_t i = 0; i < count; ++i) {
        while (uart_poll_in(uart, &bytes[i]) != 0) {
            if (k_uptime_get() >= deadline) {
                return -ETIMEDOUT;
            }
            k_sleep(K_USEC(100));
        }
    }

    return 0;
}

static int transmit(const struct device *uart, uint8_t *frame, size_t count)
{
    uint8_t echo[8];

    /* At 115200 baud allow for four bit times of bus release and the
     * twelve-bit idle interval after a framing error (datasheet 4.1).
     */
    k_sleep(K_USEC(200));

    /* Empty stale RX data after an interrupted transaction. */
    for (int i = 0; i < 128 && uart_poll_in(uart, &echo[0]) == 0; ++i) {
        /* The ESP32-S3 UART has a 128-byte RX FIFO. */
    }

    frame[count - 1] = crc8(frame, count - 1);
    for (size_t i = 0; i < count; ++i) {
        uart_poll_out(uart, frame[i]);
    }

    /* The shared data line echoes TX to RX before any driver reply. */
    int ret = receive(uart, echo, count);

    if (ret < 0) {
        return ret;
    }

    return memcmp(frame, echo, count) == 0 ? 0 : -EBADMSG;
}

int tmc2209_read(const struct device *uart, uint8_t address, uint8_t reg, uint32_t *value)
{
    uint8_t request[] = {SYNC_BYTE, address, reg, 0};
    uint8_t reply[8];
    int ret = transmit(uart, request, sizeof(request));

    if (ret < 0) {
        return ret;
    }

    ret = receive(uart, reply, sizeof(reply));
    if (ret < 0) {
        return ret;
    }

    if ((reply[0] & 0x0f) != SYNC_BYTE || reply[1] != REPLY_ADDRESS || reply[2] != reg ||
        reply[7] != crc8(reply, 7)) {
        return -EBADMSG;
    }

    *value = sys_get_be32(&reply[3]);
    return 0;
}

int tmc2209_write(const struct device *uart, uint8_t address, uint8_t reg, uint32_t value)
{
    uint8_t request[8] = {SYNC_BYTE, address, reg | TMC2209_WRITE_FLAG};

    sys_put_be32(value, &request[3]);
    int ret = transmit(uart, request, sizeof(request));

    /* Allow the driver to turn the bus around before the next request. */
    k_sleep(K_MSEC(2));
    return ret;
}
