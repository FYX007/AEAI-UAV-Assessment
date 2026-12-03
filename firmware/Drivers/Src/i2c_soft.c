/**
 * @file    i2c_soft.c
 * @brief   软件 I2C 实现（PB10=SCL，PB11=SDA，开漏输出 + 外部/内部上拉）
 * @note    选软 I2C 的原因：F103 的 I2C1(PB6/PB7) 与 PWM、I2C2(PB10/PB11) 与外设分配冲突，
 *          且 MPU6050 只需 100 kHz，软模拟最省事、可移植。若改用硬件 I2C，只需替换本文件实现，
 *          imu.c 的调用接口不变。
 */
#include "i2c_soft.h"
#include "app_config.h"
#include "delay.h"

#define SCL_H()   GPIO_SetBits(IMU_SCL_PORT, IMU_SCL_PIN)
#define SCL_L()   GPIO_ResetBits(IMU_SCL_PORT, IMU_SCL_PIN)
#define SDA_H()   GPIO_SetBits(IMU_SDA_PORT, IMU_SDA_PIN)
#define SDA_L()   GPIO_ResetBits(IMU_SDA_PORT, IMU_SDA_PIN)
#define SDA_IN()  GPIO_ReadInputDataBit(IMU_SDA_PORT, IMU_SDA_PIN)

static void i2c_dly(void) { delay_us(IMU_I2C_DELAY_US); }

void i2c_soft_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    gpio.GPIO_Mode  = GPIO_Mode_Out_OD;     /* 开漏：可读应答，需要上拉 */
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Pin   = IMU_SCL_PIN | IMU_SDA_PIN;
    GPIO_Init(GPIOB, &gpio);

    SCL_H();
    SDA_H();
}

static void i2c_start(void)
{
    SDA_H(); SCL_H(); i2c_dly();
    SDA_L(); i2c_dly();
    SCL_L(); i2c_dly();
}

static void i2c_stop(void)
{
    SDA_L(); SCL_H(); i2c_dly();
    SDA_H(); i2c_dly();
}

/* 返回 0 = 收到 ACK（从机拉低），1 = NACK */
static uint8_t i2c_write_byte(uint8_t b)
{
    uint8_t i, ack;
    for (i = 0; i < 8; i++)
    {
        if (b & 0x80) { SDA_H(); } else { SDA_L(); }
        b <<= 1;
        i2c_dly();
        SCL_H(); i2c_dly();
        SCL_L(); i2c_dly();
    }
    SDA_H(); i2c_dly();          /* 释放 SDA 让从机应答 */
    SCL_H(); i2c_dly();
    ack = SDA_IN() ? 1U : 0U;
    SCL_L(); i2c_dly();
    return ack;
}

static uint8_t i2c_read_byte(uint8_t ack)
{
    uint8_t i, b = 0;
    SDA_H();
    for (i = 0; i < 8; i++)
    {
        b <<= 1;
        SCL_H(); i2c_dly();
        if (SDA_IN()) { b |= 0x01; }
        SCL_L(); i2c_dly();
    }
    if (ack) { SDA_L(); } else { SDA_H(); }
    i2c_dly();
    SCL_H(); i2c_dly();
    SCL_L(); i2c_dly();
    SDA_H();
    return b;
}

uint8_t i2c_soft_write_reg(uint8_t dev, uint8_t reg, uint8_t val)
{
    i2c_start();
    if (i2c_write_byte(dev))      { i2c_stop(); return 1; }
    if (i2c_write_byte(reg))      { i2c_stop(); return 2; }
    if (i2c_write_byte(val))      { i2c_stop(); return 3; }
    i2c_stop();
    return 0;
}

uint8_t i2c_soft_read_regs(uint8_t dev, uint8_t reg, uint8_t *buf, uint8_t len)
{
    uint8_t i;
    i2c_start();
    if (i2c_write_byte(dev))       { i2c_stop(); return 1; }
    if (i2c_write_byte(reg))       { i2c_stop(); return 2; }
    i2c_start();                   /* 重复起始 */
    if (i2c_write_byte(dev | 0x01)){ i2c_stop(); return 3; }
    for (i = 0; i < len; i++)
    {
        buf[i] = i2c_read_byte((i + 1U < len) ? 1U : 0U);
    }
    i2c_stop();
    return 0;
}
