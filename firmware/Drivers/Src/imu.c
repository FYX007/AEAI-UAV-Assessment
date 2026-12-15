/**
 * @file    imu.c
 * @brief   MPU6050 驱动：初始化、读取原始数据、静止零偏标定
 *
 * 寄存器要点：
 *   PWR_MGMT_1(0x6B): 0x00 唤醒；1 = PLL X 轴参考
 *   SMPLRT_DIV(0x19): 采样分频
 *   CONFIG(0x1A): DLPF，取 3 -> 44 Hz 带宽（抑制底盘振动噪声）
 *   GYRO_CONFIG(0x1B): 0x08 -> ±500 dps（65.5 LSB/dps）
 *   ACCEL_CONFIG(0x1C): 0x00 -> ±2 g（16384 LSB/g）
 */
#include "imu.h"
#include "app_config.h"
#include "i2c_soft.h"
#include "delay.h"

#define MPU_REG_SMPLRT_DIV      0x19U
#define MPU_REG_CONFIG          0x1AU
#define MPU_REG_GYRO_CONFIG     0x1BU
#define MPU_REG_ACCEL_CONFIG    0x1CU
#define MPU_REG_ACCEL_XOUT_H    0x3BU
#define MPU_REG_PWR_MGMT_1      0x6BU
#define MPU_REG_WHO_AM_I        0x75U

#define GYRO_LSB_PER_DPS        65.5f       /* ±500 dps（GYRO_CONFIG=0x08） */
#define ACC_LSB_PER_G           16384.0f    /* ±2 g */

static uint8_t  s_ok = 0;
static float    s_gyro_bias[3];
static float    s_acc_bias[3];

static uint8_t imu_write(uint8_t reg, uint8_t val)
{
    return i2c_soft_write_reg(IMU_I2C_ADDR, reg, val);
}

static uint8_t imu_read_raw(int16_t acc[3], int16_t gyro[3])
{
    uint8_t buf[14];
    if (i2c_soft_read_regs(IMU_I2C_ADDR, MPU_REG_ACCEL_XOUT_H, buf, 14) != 0U)
    {
        return 1;
    }
    acc[0]  = (int16_t)((buf[0]  << 8) | buf[1]);
    acc[1]  = (int16_t)((buf[2]  << 8) | buf[3]);
    acc[2]  = (int16_t)((buf[4]  << 8) | buf[5]);
    /* buf[6..7] = 温度，跳过 */
    gyro[0] = (int16_t)((buf[8]  << 8) | buf[9]);
    gyro[1] = (int16_t)((buf[10] << 8) | buf[11]);
    gyro[2] = (int16_t)((buf[12] << 8) | buf[13]);
    return 0;
}

/* 静止标定：累计 N 次取平均作为零偏（必须在车上电后、未运动时调用） */
void imu_recalibrate(void)
{
    int32_t g_sum[3] = {0, 0, 0};
    int32_t a_sum[3] = {0, 0, 0};
    int16_t acc[3], gyro[3];
    uint16_t n = 0, i;

    for (i = 0; i < 200U; i++)          /* 预热，等 DLPF 稳定 */
    {
        if (imu_read_raw(acc, gyro) == 0U) { n++; }
        delay_ms(5);
    }
    (void)n;

    n = 0;
    for (i = 0; i < (IMU_CALIB_MS / 5U); i++)
    {
        if (imu_read_raw(acc, gyro) == 0U)
        {
            g_sum[0] += gyro[0]; g_sum[1] += gyro[1]; g_sum[2] += gyro[2];
            a_sum[0] += acc[0];  a_sum[1] += acc[1];  a_sum[2] += acc[2];
            n++;
        }
        delay_ms(5);
    }
    if (n == 0U) { return; }

    s_gyro_bias[0] = (float)g_sum[0] / (float)n;
    s_gyro_bias[1] = (float)g_sum[1] / (float)n;
    s_gyro_bias[2] = (float)g_sum[2] / (float)n;
    s_acc_bias[0]  = (float)a_sum[0] / (float)n;
    s_acc_bias[1]  = (float)a_sum[1] / (float)n;
    /* Z 轴水平时理论值为 +1 g，这里只记录 X/Y 的零偏，Z 不做修正 */
    s_acc_bias[2]  = 0.0f;
}

uint8_t imu_init(void)
{
    uint8_t who = 0;

#if APP_IMU_NO_I2C
    /* 诊断：完全不动 PB10/PB11，只等一会儿然后返回失败 */
    delay_ms(150);
    s_ok = 0;
    return 1;
#else
    i2c_soft_init();
    delay_ms(50);

    imu_write(MPU_REG_PWR_MGMT_1, 0x00);        /* 唤醒 */
    delay_ms(50);
    imu_write(MPU_REG_PWR_MGMT_1, 0x01);        /* PLL X 参考，更稳 */

    if (i2c_soft_read_regs(IMU_I2C_ADDR, MPU_REG_WHO_AM_I, &who, 1) != 0U)
    {
        s_ok = 0;
        return 1;
    }
    /* MPU6050 的 WHO_AM_I 默认 0x68；部分兼容片为 0x70/0x98，这里只做存在性检查 */
    if (who == 0x00U || who == 0xFFU)
    {
        s_ok = 0;
        return 2;
    }

    imu_write(MPU_REG_SMPLRT_DIV, 0x04);        /* 1 kHz / (1+4) = 200 Hz */
    imu_write(MPU_REG_CONFIG, 0x03);            /* DLPF 44 Hz */
    imu_write(MPU_REG_GYRO_CONFIG, 0x08);       /* ±500 dps */
    imu_write(MPU_REG_ACCEL_CONFIG, 0x00);      /* ±2 g */

    s_ok = 1;
    imu_recalibrate();
    return 0;
#endif
}

uint8_t imu_read(imu_data_t *out)
{
    int16_t acc[3], gyro[3];

    if (out == 0) { return 1; }
    if (imu_read_raw(acc, gyro) != 0U)
    {
        s_ok = 0;
        return 1;
    }
    s_ok = 1;

    out->acc_raw[0] = acc[0];   out->acc_raw[1] = acc[1];   out->acc_raw[2] = acc[2];
    out->gyro_raw[0] = gyro[0]; out->gyro_raw[1] = gyro[1]; out->gyro_raw[2] = gyro[2];

    out->acc_g[0]  = ((float)acc[0]  - s_acc_bias[0])  / ACC_LSB_PER_G;
    out->acc_g[1]  = ((float)acc[1]  - s_acc_bias[1])  / ACC_LSB_PER_G;
    out->acc_g[2]  = ((float)acc[2]  - s_acc_bias[2])  / ACC_LSB_PER_G;

    out->gyro_dps[0] = ((float)gyro[0] - s_gyro_bias[0]) / GYRO_LSB_PER_DPS;
    out->gyro_dps[1] = ((float)gyro[1] - s_gyro_bias[1]) / GYRO_LSB_PER_DPS;
    out->gyro_dps[2] = ((float)gyro[2] - s_gyro_bias[2]) / GYRO_LSB_PER_DPS;
    return 0;
}

uint8_t imu_is_ok(void)
{
    return s_ok;
}
