/**
 * @file    i2c_soft.h
 * @brief   软件 I2C（开漏模拟），仅主机模式，约 100 kHz
 */
#ifndef __I2C_SOFT_H
#define __I2C_SOFT_H

#include "stm32f10x.h"

void    i2c_soft_init(void);
uint8_t i2c_soft_write_reg(uint8_t dev, uint8_t reg, uint8_t val);
uint8_t i2c_soft_read_regs(uint8_t dev, uint8_t reg, uint8_t *buf, uint8_t len);

#endif
