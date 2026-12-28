#ifndef BATCHFDM_TMC2209_H_
#define BATCHFDM_TMC2209_H_

#include <stdint.h>
#include <zephyr/device.h>

#define TMC2209_GCONF 0x00
#define TMC2209_IFCNT 0x02
#define TMC2209_NODECONF 0x03
#define TMC2209_IOIN 0x06
#define TMC2209_VERSION 0x21

int tmc2209_read(const struct device *uart, uint8_t address, uint8_t reg, uint32_t *value);
int tmc2209_write(const struct device *uart, uint8_t address, uint8_t reg, uint32_t value);

#endif
